"""Chuẩn bị ảnh tự quay để gán nhãn (Roboflow, CVAT...): bỏ khung gần trùng + gán nhãn sẵn bằng model ONNX.

    python tools/prep_label_set.py --src data/capture --out data/label_set

Kết quả (định dạng YOLO, kéo cả thư mục vào Roboflow Upload là nhận cả ảnh lẫn box):
    <out>/images/*.jpg  <out>/labels/*.txt  <out>/data.yaml  + <out>.zip
Nhãn sẵn chỉ là gợi ý: phải duyệt lại từng ảnh (mũ lưỡi trai, mũ vải -> no_helmet; mũ cầm trên tay -> không gán).
"""
import argparse
import glob
import os
import shutil
import sys

import cv2
import numpy as np
import onnxruntime as ort

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'training'))
from ppe_eval import CLASSES, decode, letterbox, nms  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument('--src', nargs='+', default=['data/capture'])
ap.add_argument('--out', default='data/label_set')
ap.add_argument('--onnx', default='models/yolo26n_ppe4_512x288.onnx')
ap.add_argument('--diff', type=float, default=4.0, help='bỏ khung nếu khác khung giữ trước đó < diff (thang 0-255)')
ap.add_argument('--conf', type=float, default=0.4)
ap.add_argument('--no-prelabel', action='store_true')
ap.add_argument('--keep-grey', action='store_true', help='không bỏ ảnh xám ở đầu phiên quay')
args = ap.parse_args()

if os.path.isdir(args.out) and os.listdir(args.out) and not os.path.isfile(f'{args.out}/data.yaml'):
    sys.exit(f'{args.out} đã có dữ liệu khác, chọn --out khác')
shutil.rmtree(args.out, ignore_errors=True)
os.makedirs(f'{args.out}/images')
os.makedirs(f'{args.out}/labels')
sess = None if args.no_prelabel else ort.InferenceSession(args.onnx, providers=['CPUExecutionProvider'])

imgs = sorted(p for d in args.src for p in glob.glob(f'{d}/*') if p.lower().endswith(('.jpg', '.jpeg', '.png')))


def grey_score(im):
    """Tỉ lệ pixel xám trung tính, cùng một mức sáng: vùng ffmpeg chưa giải mã được (trước I-frame đầu tiên)."""
    s = cv2.resize(im, (192, 108), interpolation=cv2.INTER_AREA).astype(np.int16)
    sat, v = s.max(2) - s.min(2), s.mean(2)
    m = sat < 8
    return float((m & (np.abs(v - np.median(v[m])) < 6)).mean()) if m.any() else 0.0


# Ảnh xám chỉ nằm ở ĐẦU mỗi phiên (sc3336_MMDD_HHMMSS_<số>). Ảnh trời sáng, tường trắng cháy sáng có điểm
# 0.20-0.24 ở giữa phiên nên chỉ bỏ dãy ảnh liên tiếp từ đầu phiên, ảnh lỗi thật có điểm 0.27-1.0.
grey = set()
if not args.keep_grey:
    sessions = {}
    for p in imgs:
        sessions.setdefault(os.path.basename(p).rsplit('_', 1)[0], []).append(p)
    for lst in sessions.values():
        for p in lst:
            if grey_score(cv2.imread(p)) <= 0.25:
                break
            grey.add(p)
prev, kept, n_box = None, 0, np.zeros(len(CLASSES), int)
for p in imgs:
    if p in grey:
        continue
    im = cv2.imread(p)
    g = cv2.resize(cv2.cvtColor(im, cv2.COLOR_BGR2GRAY), (64, 36), interpolation=cv2.INTER_AREA).astype(np.float32)
    if prev is not None and np.abs(g - prev).mean() < args.diff:
        continue
    prev = g
    kept += 1
    stem = os.path.splitext(os.path.basename(p))[0]
    shutil.copy(p, f'{args.out}/images/{os.path.basename(p)}')
    lines = []
    if sess:
        lb, r, left, top = letterbox(im, *sess.get_inputs()[0].shape[2:])
        x = lb[:, :, ::-1].transpose(2, 0, 1)[None].astype(np.float32) / 255
        b, s, c = decode(sess.run(None, {'images': x}), args.conf)
        k = nms(b, s, np.where(c == 1, 2, c), 0.6)  # helmet/no_helmet trên cùng đầu: giữ box điểm cao hơn
        H0, W0 = im.shape[:2]
        for (x1, y1, x2, y2), ci in zip((b[k] - [left, top, left, top]) / r, c[k]):
            x1, x2 = np.clip([x1, x2], 0, W0)
            y1, y2 = np.clip([y1, y2], 0, H0)
            if x2 - x1 < 2 or y2 - y1 < 2:
                continue
            lines.append(f'{ci} {(x1 + x2) / 2 / W0:.6f} {(y1 + y2) / 2 / H0:.6f} {(x2 - x1) / W0:.6f} {(y2 - y1) / H0:.6f}')
            n_box[ci] += 1
    open(f'{args.out}/labels/{stem}.txt', 'w').write('\n'.join(lines))

with open(f'{args.out}/data.yaml', 'w') as f:
    f.write(f'nc: {len(CLASSES)}\nnames: {CLASSES}\n')
shutil.make_archive(args.out, 'zip', args.out)
print(f'{len(imgs)} ảnh -> giữ {kept} (bỏ {len(grey)} ảnh xám đầu phiên, {len(imgs) - len(grey) - kept} khung gần trùng)')
print('box gán sẵn:', dict(zip(CLASSES, n_box.tolist())))
print(f'thư mục: {args.out}  | zip: {args.out}.zip')
