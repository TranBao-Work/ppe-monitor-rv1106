"""ONNX (6 output) -> RKNN INT8 cho RV1106, rồi đo mAP trên simulator và so với ONNX FP32.

    python convert_rknn.py --onnx ../models/yolo26n_ppe4_512x288.onnx --hw 288 512 \
        --calib ../data/calib --test ../data/ppe4/test_public/images --out ../ppe_app/model/ppe.rknn

--calib: khoảng 200-350 ảnh, nên có ảnh chụp từ chính camera sẽ dùng, không cần nhãn.
Cần rknn-toolkit2 2.3.2. KHÔNG dùng bản 1.6.0: simulator vẫn đúng nhưng NPU thật chạy sai khối attention của YOLO26.
Máy có cài ROS: chạy bằng `env -u PYTHONPATH python ...` để không lẫn thư viện.
"""
import argparse
import glob
import os
import random

import cv2
import numpy as np
import onnxruntime as ort
from rknn.api import RKNN

from ppe_eval import eval_map, letterbox

ap = argparse.ArgumentParser()
ap.add_argument('--onnx', required=True)
ap.add_argument('--calib', nargs='+', required=True, help='thư mục ảnh calibration (không cần nhãn)')
ap.add_argument('--test', nargs='+', help='một hoặc nhiều thư mục images (có labels bên cạnh) để đo mAP')
ap.add_argument('--out', help='file .rknn (mặc định: cạnh file onnx)')
ap.add_argument('--target', default='rv1106')
ap.add_argument('--algo', default='normal', choices=['normal', 'mmse', 'kl_divergence'])
ap.add_argument('--max-calib', type=int, default=300)
ap.add_argument('--hw', type=int, nargs=2, default=[288, 512], metavar=('H', 'W'))
ap.add_argument('--analyze', action='store_true', help='chạy accuracy_analysis (so sánh từng layer)')
args = ap.parse_args()

H, W = args.hw
out = args.out or os.path.splitext(args.onnx)[0] + f'_{args.target}_int8_{args.algo}.rknn'
work = os.path.join(os.path.dirname(os.path.abspath(out)), 'calib_letterbox')

# Calibration: letterbox sẵn về đúng HxW để toolkit không resize méo ảnh
imgs = [p for d in args.calib for p in glob.glob(f'{d}/**/*', recursive=True)
        if p.lower().endswith(('.jpg', '.jpeg', '.png'))]
random.seed(0)
imgs = random.sample(imgs, min(args.max_calib, len(imgs)))
os.makedirs(work, exist_ok=True)
with open(os.path.join(work, 'dataset.txt'), 'w') as f:
    for i, p in enumerate(imgs):
        dst = os.path.join(work, f'{i:04d}.jpg')
        cv2.imwrite(dst, letterbox(cv2.imread(p), H, W)[0], [cv2.IMWRITE_JPEG_QUALITY, 98])
        f.write(dst + '\n')
print(f'calibration: {len(imgs)} ảnh từ {args.calib}')

rknn = RKNN(verbose=False)
rknn.config(mean_values=[[0, 0, 0]], std_values=[[255, 255, 255]],
            target_platform=args.target, quantized_algorithm=args.algo)
assert rknn.load_onnx(model=args.onnx) == 0, 'load_onnx lỗi'
assert rknn.build(do_quantization=True, dataset=os.path.join(work, 'dataset.txt')) == 0, 'build lỗi'
assert rknn.export_rknn(out) == 0, 'export lỗi'
print(f'-> {out} ({os.path.getsize(out) / 1e6:.2f} MB)')

if args.analyze:
    sample = cv2.imread(open(os.path.join(work, 'dataset.txt')).readline().strip())
    rknn.accuracy_analysis(inputs=[cv2.cvtColor(sample, cv2.COLOR_BGR2RGB)],
                           output_dir=os.path.join(os.path.dirname(out), 'snapshot'))

if args.test:
    assert rknn.init_runtime() == 0, 'init simulator lỗi'
    sess = ort.InferenceSession(args.onnx, providers=['CPUExecutionProvider'])

    def run_onnx(rgb):
        x = rgb.transpose(2, 0, 1)[None].astype(np.float32) / 255
        return sess.run(None, {sess.get_inputs()[0].name: x})

    def run_rknn(rgb):
        return rknn.inference(inputs=[rgb[None]], data_format='nhwc')

    # Parity từng tensor trên vài ảnh test: cosine giữa INT8 (simulator) và FP32
    tests = sorted(glob.glob(f'{args.test[0]}/*'))[:5]
    for p in tests:
        rgb = letterbox(cv2.imread(p), H, W)[0][:, :, ::-1].copy()
        cos = [float(np.dot(a.ravel(), b.ravel()) / (np.linalg.norm(a) * np.linalg.norm(b) + 1e-9))
               for a, b in zip(run_onnx(rgb), run_rknn(rgb))]
        print(f'{os.path.basename(p)[:30]:30s} cosine:', ' '.join(f'{c:.4f}' for c in cos))

    for d in args.test:
        name = os.path.basename(os.path.dirname(d.rstrip('/')))
        ap_fp = eval_map(run_onnx, d, H, W, tag=f'{name} ONNX FP32')
        ap_q = eval_map(run_rknn, d, H, W, tag=f'{name} RKNN INT8 ({args.algo})')
        print(f'{name} Δ mAP50 (INT8 - FP32) = {np.nanmean(ap_q[:, 0]) - np.nanmean(ap_fp[:, 0]):+.3f}')

rknn.release()
