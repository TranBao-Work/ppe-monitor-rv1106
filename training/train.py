"""Huấn luyện YOLO26n 4 lớp PPE. Nên chạy trên GPU (Google Colab T4 là đủ).

    python train.py --data ../data/ppe4/ppe4.yaml                                  # từ trọng số COCO
    python train.py --data ../data/ppe4/ppe4.yaml --init runs/ppe4/weights/best.pt --finetune --name ppe4_ft

--finetune: dùng khi đã có model tốt và chỉ thêm ảnh ở nơi lắp đặt mới. Phải ghi rõ AdamW: để optimizer='auto' thì
Ultralytics bỏ qua lr0 và tự chọn lr lớn hơn nhiều, mAP tụt ngay từ các epoch đầu.
"""
import argparse
import os

from ultralytics import YOLO

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--data', required=True)
ap.add_argument('--init', default='yolo26n.pt', help='trọng số khởi tạo (mặc định: COCO, tự tải)')
ap.add_argument('--finetune', action='store_true')
ap.add_argument('--imgsz', type=int, default=640)
ap.add_argument('--epochs', type=int, help='mặc định 150, hoặc 60 với --finetune')
ap.add_argument('--batch', type=int, default=32)
ap.add_argument('--name', default='ppe4')
ap.add_argument('--device', help="ví dụ 0 hoặc cpu")
args = ap.parse_args()

extra = dict(optimizer='AdamW', lr0=0.0002, warmup_epochs=0) if args.finetune else {}
if args.device:
    extra['device'] = args.device
model = YOLO(args.init)
model.train(data=args.data, imgsz=args.imgsz, epochs=args.epochs or (60 if args.finetune else 150), patience=30,
            batch=args.batch, mixup=0.1, project=os.path.abspath('runs'), name=args.name, **extra)
print('->', model.trainer.best)
