"""Decode + đánh giá mAP cho YOLO26n PPE (head one2one, 6 output), chỉ dùng numpy/cv2.

Dùng chung cho FP32 (ONNX), INT8 (simulator) và INT8 trên NPU thật, nên các số so sánh trực tiếp được với nhau.
"""
import glob
import os

import cv2
import numpy as np

CLASSES = ['person', 'helmet', 'no_helmet', 'vest']
STRIDES = (8, 16, 32)
IOUV = np.linspace(0.5, 0.95, 10)


def letterbox(im, h, w):
    r = min(h / im.shape[0], w / im.shape[1])
    nh, nw = round(im.shape[0] * r), round(im.shape[1] * r)
    top, left = (h - nh) // 2, (w - nw) // 2
    out = np.full((h, w, 3), 114, np.uint8)
    out[top:top + nh, left:left + nw] = cv2.resize(im, (nw, nh))
    return out, r, left, top


def decode(outs, conf=0.25):
    """outs: [box_8, cls_8, box_16, cls_16, box_32, cls_32], mỗi tensor (1, C, H, W)."""
    B, S, C = [], [], []
    for i, s in enumerate(STRIDES):
        b, c = outs[2 * i][0], outs[2 * i + 1][0]
        H, W = b.shape[1:]
        gy, gx = np.mgrid[0:H, 0:W] + 0.5
        sc, ci = c.max(0), c.argmax(0)
        m = sc > conf
        l, t, r, bt = b[:, m]
        B.append(np.stack([gx[m] - l, gy[m] - t, gx[m] + r, gy[m] + bt], 1) * s)
        S.append(sc[m])
        C.append(ci[m])
    return np.concatenate(B), np.concatenate(S), np.concatenate(C)


def box_iou(a, b):
    lt = np.maximum(a[:, None, :2], b[None, :, :2])
    rb = np.minimum(a[:, None, 2:], b[None, :, 2:])
    inter = np.prod(np.clip(rb - lt, 0, None), 2)
    area = lambda x: np.prod(x[:, 2:] - x[:, :2], 1)
    return inter / (area(a)[:, None] + area(b)[None] - inter + 1e-9)


def nms(b, s, c, iou_thr=0.7):
    """NMS theo lớp (chỉ cần cho head one2many)."""
    keep, order = [], np.argsort(-s)
    off = b + c[:, None] * 4096.0
    while len(order):
        i = order[0]
        keep.append(i)
        order = order[1:][box_iou(off[i:i + 1], off[order[1:]])[0] < iou_thr]
    return np.array(keep, int)


def match(pred_cls, gt_cls, ious):  # ious: (n_gt, n_pred)
    correct = np.zeros((len(pred_cls), len(IOUV)), bool)
    ious = ious * (gt_cls[:, None] == pred_cls[None])
    for i, t in enumerate(IOUV):
        m = np.argwhere(ious >= t)
        if len(m):
            m = m[ious[m[:, 0], m[:, 1]].argsort()[::-1]]
            m = m[np.unique(m[:, 1], return_index=True)[1]]
            m = m[np.unique(m[:, 0], return_index=True)[1]]
            correct[m[:, 1], i] = True
    return correct


def ap101(tp, conf, n_gt):
    if n_gt == 0:
        return float('nan')  # lớp không có trong tập test: bỏ khỏi trung bình (giống Ultralytics val)
    if len(tp) == 0:
        return 0.0
    o = np.argsort(-conf)
    tpc, fpc = np.cumsum(tp[o]), np.cumsum(1 - tp[o])
    rec, prec = tpc / n_gt, tpc / (tpc + fpc)
    mrec = np.concatenate([[0], rec, [1]])
    mpre = np.flip(np.maximum.accumulate(np.flip(np.concatenate([[1], prec, [0]]))))
    x = np.linspace(0, 1, 101)
    trapz = getattr(np, 'trapezoid', None) or np.trapz
    return float(trapz(np.interp(x, mrec, mpre), x))


def eval_map(infer, img_dir, h=384, w=640, use_nms=False, conf=0.001, max_det=300, tag=''):
    """infer(rgb_uint8_hwc) -> 6 output. Nhãn YOLO lấy theo đường dẫn /images/ -> /labels/."""
    stats, gts = [], []
    for img in sorted(glob.glob(f'{img_dir}/*')):
        im0 = cv2.imread(img)
        H0, W0 = im0.shape[:2]
        lb, r, left, top = letterbox(im0, h, w)
        b, s, c = decode(infer(lb[:, :, ::-1].copy()), conf)
        if use_nms and len(b):
            k = nms(b, s, c)
            b, s, c = b[k], s[k], c[k]
        k = np.argsort(-s)[:max_det]
        b, s, c = (b[k] - [left, top, left, top]) / r, s[k], c[k]
        lbl = os.path.splitext(img.replace('/images/', '/labels/'))[0] + '.txt'
        g = np.array([l.split() for l in open(lbl) if l.strip()], float).reshape(-1, 5)
        gc = g[:, 0].astype(int)
        gb = np.stack([(g[:, 1] - g[:, 3] / 2) * W0, (g[:, 2] - g[:, 4] / 2) * H0,
                       (g[:, 1] + g[:, 3] / 2) * W0, (g[:, 2] + g[:, 4] / 2) * H0], 1)
        ious = box_iou(gb, b) if len(b) and len(gb) else np.zeros((len(gb), len(b)))
        stats.append((match(c, gc, ious), s, c))
        gts.append(gc)
    tp = np.concatenate([t for t, _, _ in stats])
    sc = np.concatenate([s for _, s, _ in stats])
    pc = np.concatenate([c for _, _, c in stats])
    gc = np.concatenate(gts)
    ap = np.array([[ap101(tp[pc == k, j], sc[pc == k], (gc == k).sum()) for j in range(len(IOUV))]
                   for k in range(len(CLASSES))])
    print(f'{tag:24s} mAP50={np.nanmean(ap[:, 0]):.3f}  mAP50-95={np.nanmean(ap):.3f}  AP50:',
          {CLASSES[k]: round(float(ap[k, 0]), 3) for k in range(len(CLASSES)) if not np.isnan(ap[k, 0])})
    return ap
