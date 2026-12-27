"""Đo model RKNN với suy luận chạy THẬT trên NPU của board (qua adb + bench_npu), một hoặc nhiều model, cùng bộ test.
Mỗi model x mỗi tập: mAP (ppe_eval.eval_map), precision/recall ở điểm làm việc của ppe_app (conf 0.35, loại trùng IoU 0.6)
và điều kiện vi phạm cấp khung, trước debounce. Khác ppe_app: chưa bỏ qua đầu thấp hơn 7 px và người chạm mép khung.

    python eval_on_board.py --models ../ppe_app/model/ppe.rknn --test ../data/ppe4/test_public ../data/ppe4/test_own \
        --out board_eval.txt

Cần: đã chạy ppe_app/build.sh, và ppe_app/deploy.sh push (để có runtime 2.3.2 trên board).
Chạy được khi ppe_app đang chạy (dùng chung NPU, chỉ chậm hơn). Ảnh được đẩy lên flash từng tập rồi xóa.
"""
import argparse
import glob
import hashlib
import os
import shutil
import subprocess
import tempfile

import cv2
import numpy as np

from ppe_eval import CLASSES, box_iou, decode, eval_map, letterbox

ap = argparse.ArgumentParser()
ap.add_argument('--models', nargs='+', required=True)
ap.add_argument('--hw', type=int, nargs=2, default=[288, 512])
ap.add_argument('--test', nargs='+', required=True, help='thư mục có images/ và labels/')
ap.add_argument('--out', required=True)
ap.add_argument('--ld', default='/root/ppe_app/lib', help='thư mục librknnmrt.so 2.3.2 trên board')
args = ap.parse_args()
H, W = args.hw
CONF, DEDUP, MIN_PERSON_H, VEST_IOA = 0.35, 0.6, 80, 0.3
P, NOH, VEST = 0, 2, 3
log = open(args.out, 'w', buffering=1)


def say(*a):
    s = ' '.join(str(x) for x in a)
    print(s, flush=True)
    log.write(s + '\n')


sh = lambda cmd: subprocess.run(['adb', 'shell', cmd], check=True, capture_output=True, text=True).stdout
key = lambda rgb: hashlib.md5(rgb.tobytes()).hexdigest()


def load_dump(d):
    outs = []
    for i, line in enumerate(open(f'{d}/attrs.txt')):
        _, _, h, w, c, zp, scale, _ = line.split()
        h, w, c, zp, scale = int(h), int(w), int(c), int(zp), float(scale)
        q = np.fromfile(f'{d}/out_{i}.bin', np.int8).reshape(h, w, c)
        outs.append(((q.astype(np.float32) - zp) * scale).transpose(2, 0, 1)[None])
    return outs


def run_on_board(model, img_dir, work):
    """Trả về dict md5(rgb) -> 6 output."""
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(f'{work}/in')
    imgs = sorted(glob.glob(f'{img_dir}/*'))
    rgbs = []
    for i, p in enumerate(imgs):
        rgb = letterbox(cv2.imread(p), H, W)[0][:, :, ::-1].copy()
        rgb.tofile(f'{work}/in/{i:04d}.rgb')
        rgbs.append(rgb)
    name = os.path.basename(model)
    sh('rm -rf /root/ppe_bench/cmp && mkdir -p /root/ppe_bench/cmp')
    subprocess.run(['adb', 'push', f'{work}/in', '/root/ppe_bench/cmp/'], check=True, capture_output=True)
    sh(f'cd /root/ppe_bench && for f in cmp/in/*.rgb; do n=$(basename $f .rgb); mkdir -p cmp/out/$n; '
       f'LD_LIBRARY_PATH={args.ld} ./bench_npu {name} 1 $f cmp/out/$n >/dev/null 2>&1; done')
    subprocess.run(['adb', 'pull', '/root/ppe_bench/cmp/out', f'{work}/out'], check=True, capture_output=True)
    sh('rm -rf /root/ppe_bench/cmp; sync')
    cache = {key(rgb): load_dump(f'{work}/out/{i:04d}') for i, rgb in enumerate(rgbs)}
    assert len(cache) == len(imgs), f'chỉ có {len(cache)}/{len(imgs)} kết quả từ board'
    return cache


def violations(boxes, cls):
    """Điều kiện vi phạm của ppe_app (Rules::evaluate), bản rút gọn."""
    no_helmet = bool((cls == NOH).any())
    no_vest = False
    for b in boxes[cls == P]:
        if b[3] - b[1] < MIN_PERSON_H:
            continue
        ux1, uy1, ux2, uy2 = b[0], b[1], b[2], b[1] + (b[3] - b[1]) / 2
        ok = False
        for v in boxes[cls == VEST]:
            ix, iy = min(ux2, v[2]) - max(ux1, v[0]), min(uy2, v[3]) - max(uy1, v[1])
            area = (v[2] - v[0]) * (v[3] - v[1])
            if ix > 0 and iy > 0 and area > 0 and ix * iy / area >= VEST_IOA:
                ok = True
                break
        no_vest |= not ok
    return no_helmet, no_vest


def dedup(b, s, c):
    keep = []
    for i in np.argsort(-s):
        if all(c[k] != c[i] or box_iou(b[k:k + 1], b[i:i + 1])[0, 0] <= DEDUP for k in keep):
            keep.append(i)
    return b[keep], s[keep], c[keep]


def operating_point(infer, d):
    tp, fp, fn = np.zeros(4, int), np.zeros(4, int), np.zeros(4, int)
    conf = {k: [0, 0, 0, 0] for k in ('any', 'no_helmet', 'no_vest')}  # TP FP FN TN
    for p in sorted(glob.glob(f'{d}/*')):
        im0 = cv2.imread(p)
        H0, W0 = im0.shape[:2]
        lb, r, left, top = letterbox(im0, H, W)
        b, s, c = decode(infer(lb[:, :, ::-1].copy()), CONF)
        if len(b):
            b, s, c = dedup(np.clip(b, 0, [W - 1, H - 1, W - 1, H - 1]), s, c)
        lbl = os.path.splitext(p.replace('/images/', '/labels/'))[0] + '.txt'
        g = np.array([l.split() for l in open(lbl) if l.strip()], float).reshape(-1, 5)
        gc = g[:, 0].astype(int)
        gb = np.stack([(g[:, 1] - g[:, 3] / 2) * W0, (g[:, 2] - g[:, 4] / 2) * H0,
                       (g[:, 1] + g[:, 3] / 2) * W0, (g[:, 2] + g[:, 4] / 2) * H0], 1) * r + [left, top, left, top]
        for k in range(4):
            pi, gi = np.where(c == k)[0], np.where(gc == k)[0]
            used, hit = set(), 0
            for i in pi[np.argsort(-s[pi])]:
                best, bj = 0.5, -1
                for j in gi:
                    if j not in used:
                        v = box_iou(b[i:i + 1], gb[j:j + 1])[0, 0]
                        if v >= best:
                            best, bj = v, j
                if bj >= 0:
                    used.add(bj)
                    hit += 1
            tp[k] += hit
            fp[k] += len(pi) - hit
            fn[k] += len(gi) - hit
        pn, pv = violations(b, c)
        gn, gv = violations(gb, gc)
        for k, x, y in (('any', pn or pv, gn or gv), ('no_helmet', pn, gn), ('no_vest', pv, gv)):
            conf[k][0 if x and y else 1 if x else 2 if y else 3] += 1
    return tp, fp, fn, conf


work_root = tempfile.mkdtemp(prefix='ppe_eval_')
BENCH = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../ppe_app/build/bench_npu')
sh('mkdir -p /root/ppe_bench')
subprocess.run(['adb', 'push', BENCH, '/root/ppe_bench/'], check=True, capture_output=True)
say(f'# NPU thật, {W}x{H}')
say(f'# Điểm làm việc: conf {CONF}, dedup IoU {DEDUP}, khớp IoU 0.5; điều kiện vi phạm cấp khung, chưa debounce')
for m in args.models:
    name = os.path.basename(m)
    subprocess.run(['adb', 'push', m, '/root/ppe_bench/'], check=True, capture_output=True)
    say(f'\n## {name}')
    for root in args.test:
        ts, d = os.path.basename(os.path.normpath(root)), f'{root}/images'
        cache = run_on_board(m, d, f'{work_root}/{ts}')
        infer = lambda rgb: cache[key(rgb)]
        a = eval_map(infer, d, H, W, tag=f'{ts}')
        say(f'{ts:11s} mAP50={np.nanmean(a[:, 0]):.3f} mAP50-95={np.nanmean(a):.3f} AP50:',
            {CLASSES[k]: round(float(a[k, 0]), 3) for k in range(4) if not np.isnan(a[k, 0])})
        tp, fp, fn, conf = operating_point(infer, d)
        for k in range(4):
            if tp[k] + fn[k] == 0 and fp[k] == 0:
                continue
            pr = tp[k] / max(tp[k] + fp[k], 1)
            rc = tp[k] / max(tp[k] + fn[k], 1)
            say(f'    @0.35 {CLASSES[k]:9s} TP {tp[k]:3d} FP {fp[k]:3d} FN {fn[k]:3d}  P {pr:.3f}  R {rc:.3f}')
        for k, (a_, b_, c_, d_) in conf.items():
            say(f'    khung {k:9s} TP {a_:3d} FP {b_:3d} FN {c_:3d} TN {d_:3d}')
shutil.rmtree(work_root, ignore_errors=True)
