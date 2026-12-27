"""Xuất YOLO26 sang ONNX cho RV1106: head one2one (không cần NMS), tách thành 6 output.

    python export_onnx.py --weights runs/ppe4/weights/best.pt --hw 288 512 --out ../models/ppe4_512x288.onnx \
        --check ../data/ppe4/images/test

Output: box_8, cls_8, box_16, cls_16, box_32, cls_32. box là khoảng cách l, t, r, b tính theo stride, cls đã qua sigmoid.
Giải mã: (cx - l, cy - t, cx + r, cy + b) * stride với cx = x + 0.5, cy = y + 0.5 (ppe_eval.decode, ppe_app/src/detector.cc).
--check: so box của ONNX với model PyTorch gốc trên vài ảnh, meanIoU phải > 0.95.
"""
import argparse
import copy
import glob
import os
import types

import onnx
import onnxslim
import torch
from ultralytics import YOLO

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--weights', required=True)
ap.add_argument('--hw', type=int, nargs=2, default=[288, 512], metavar=('H', 'W'), help='bội của 32')
ap.add_argument('--out', required=True)
ap.add_argument('--check', help='thư mục ảnh để so với PyTorch')
args = ap.parse_args()
H, W = args.hw

ref = YOLO(args.weights).model.float().eval()
ref.model[-1].end2end = True    # phải đặt TRƯỚC fuse(), vì fuse() xóa head không dùng
ref = ref.fuse()
model = copy.deepcopy(ref)
det = model.model[-1]
assert det.end2end and det.reg_max == 1, 'Cần model YOLO26 (không DFL, có head one2one)'
assert det.stride.tolist() == [8.0, 16.0, 32.0]


def split_forward(self, x):
    out = []
    for i in range(self.nl):
        out += [self.one2one_cv2[i](x[i]), self.one2one_cv3[i](x[i]).sigmoid()]
    return out


det.forward = types.MethodType(split_forward, det)
os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
torch.onnx.export(model, torch.zeros(1, 3, H, W), args.out, opset_version=12, dynamo=False, input_names=['images'],
                  output_names=[f'{k}_{s}' for s in (8, 16, 32) for k in ('box', 'cls')], do_constant_folding=True)
onnx.save(onnxslim.slim(onnx.load(args.out)), args.out)
for o in onnx.load(args.out).graph.output:
    print(f'{o.name:7s}', [d.dim_value for d in o.type.tensor_type.shape.dim])
print('->', args.out)

if args.check:
    import cv2
    import numpy as np
    import onnxruntime as ort

    from ppe_eval import box_iou, decode, letterbox
    sess = ort.InferenceSession(args.out, providers=['CPUExecutionProvider'])
    for p in sorted(glob.glob(f'{args.check}/*'))[:5]:
        x = letterbox(cv2.imread(p), H, W)[0][:, :, ::-1].transpose(2, 0, 1)[None].astype(np.float32) / 255
        with torch.no_grad():
            y = ref(torch.from_numpy(x.copy()))
        y = (y[0] if isinstance(y, (list, tuple)) else y)[0].numpy()    # (300, 6): x1 y1 x2 y2 score cls
        y = y[y[:, 4] > 0.25]
        b, _, c = decode(sess.run(None, {'images': x}))
        ious = [box_iou(r[None, :4], b[c == int(r[5])]).max() if (c == int(r[5])).any() else 0 for r in y]
        print(f'{os.path.basename(p)[:40]:40s} PyTorch {len(y):3d} box, ONNX {len(b):3d} box, '
              f'meanIoU {np.mean(ious) if ious else 1:.3f}')
