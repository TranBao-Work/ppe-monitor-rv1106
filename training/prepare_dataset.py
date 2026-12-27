"""Gộp một hoặc nhiều dataset định dạng YOLO (ví dụ Roboflow export "YOLOv8") về 4 lớp person, helmet, no_helmet, vest.

    python prepare_dataset.py --public ../data/css --own ../data/my_dataset --out ../data/ppe4

  --public  dataset công khai: giữ nguyên cách chia train/valid/test có sẵn, giảm bớt ảnh nền trong train
  --own     ảnh tự quay từ camera của bạn: chia theo PHIÊN QUAY và nhân bản trong train để không bị ảnh công khai lấn át

Ảnh tự quay phải đặt tên <phiên>_<số khung>.jpg (tools/capture_frames.sh đã đặt sẵn như vậy; đuôi Roboflow thêm vào
được bỏ qua). Mỗi phiên: 75% khung đầu vào train, 10% kế tiếp vào val, 15% cuối vào test. Không chia ngẫu nhiên, vì các
khung liền nhau gần như giống hệt: test sẽ "lộ" vào train và mAP bị ảo.

Kết quả: <out>/{images,labels}/{train,val,test}, <out>/ppe4.yaml, và test riêng từng nguồn <out>/test_public, <out>/test_own.
"""
import argparse
import glob
import os
import random
import re
import shutil
from collections import Counter, defaultdict
from pathlib import Path

import yaml

CLASSES = ['person', 'helmet', 'no_helmet', 'vest']
# Tên lớp trong dataset nguồn (chữ thường, '-' và khoảng trắng đổi thành '_') -> lớp đích. Lớp không có ở đây bị bỏ.
SYNONYMS = {'person': 'person', 'worker': 'person',
            'helmet': 'helmet', 'hardhat': 'helmet', 'hard_hat': 'helmet',
            'no_helmet': 'no_helmet', 'no_hardhat': 'no_helmet', 'head': 'no_helmet',
            'vest': 'vest', 'safety_vest': 'vest', 'safetyvest': 'vest'}
FRAME = re.compile(r'(.+?)_(\d+)(?:_(?:jpg|jpeg|png)\.rf\..+)?$', re.I)

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--public', nargs='*', default=[], help='thư mục dataset công khai đã giải nén (có data.yaml)')
ap.add_argument('--own', nargs='*', default=[], help='thư mục dataset tự quay đã giải nén (có data.yaml)')
ap.add_argument('--out', default='../data/ppe4')
ap.add_argument('--bg-ratio', type=float, default=0.05, help='tỉ lệ ảnh không có box giữ lại trong train của --public')
ap.add_argument('--repeat-own', type=int, default=3, help='số lần lặp ảnh train của --own')
args = ap.parse_args()
if not args.public and not args.own:
    ap.error('cần ít nhất một thư mục ở --public hoặc --own')

out = Path(args.out).resolve()
if out.exists() and any(out.iterdir()):
    if not (out / 'ppe4.yaml').exists():
        ap.error(f'{out} đã có dữ liệu khác, chọn --out khác')
    shutil.rmtree(out)
random.seed(0)


def label_of(img):
    p = Path(img)
    parts = list(p.parts)
    i = len(parts) - 1 - parts[::-1].index('images')   # thư mục images gần ảnh nhất
    parts[i] = 'labels'
    return Path(*parts).with_suffix('.txt')


def split_from_path(p):
    parts = {x.lower() for x in Path(p).parts[-4:]}
    return 'test' if 'test' in parts else 'val' if parts & {'val', 'valid', 'validation'} else 'train'


def split_by_session(imgs):
    """{ảnh: train/val/test} theo vị trí của khung trong phiên quay."""
    sessions = defaultdict(list)
    for p in imgs:
        m = FRAME.match(Path(p).stem)
        if not m:
            raise SystemExit(f'Tên ảnh không theo dạng <phiên>_<số khung>: {p}')
        sessions[m[1]].append((int(m[2]), p))
    result = {}
    for name, frames in sorted(sessions.items()):
        frames.sort()
        for i, (_, p) in enumerate(frames):
            f = i / len(frames)
            result[p] = 'train' if f < 0.75 else 'val' if f < 0.85 else 'test'
        print(f'  phiên {name}: {len(frames)} ảnh')
    return result


def add(root, tag):
    found = sorted(glob.glob(f'{root}/**/data.yaml', recursive=True))
    if not found:
        raise SystemExit(f'Không thấy data.yaml trong {root}')
    names = yaml.safe_load(open(found[0]))['names']
    names = [names[k] for k in sorted(names)] if isinstance(names, dict) else names
    key = lambda s: s.strip().lower().replace('-', '_').replace(' ', '_')
    idmap = {i: CLASSES.index(SYNONYMS[key(n)]) for i, n in enumerate(names) if key(n) in SYNONYMS}
    print(f'[{tag}] {root}\n  dùng:', {names[k]: CLASSES[v] for k, v in idmap.items()})
    print('  bỏ  :', [n for i, n in enumerate(names) if i not in idmap])
    imgs = sorted(p for p in glob.glob(f'{root}/**/*', recursive=True)
                  if p.lower().endswith(('.jpg', '.jpeg', '.png')) and 'images' in Path(p).parts)
    split = split_by_session(imgs) if tag == 'own' else {p: split_from_path(p) for p in imgs}

    items = defaultdict(list)
    for img in imgs:
        lines, lbl = [], label_of(img)
        if lbl.exists():
            for ln in lbl.read_text().splitlines():
                v = ln.split()
                if len(v) == 5 and int(v[0]) in idmap:   # chỉ lấy box, bỏ polygon
                    lines.append(' '.join([str(idmap[int(v[0])])] + v[1:]))
        items[split[img]].append((img, lines))

    if tag == 'public':   # quá nhiều ảnh nền làm model bỏ sót
        bg = [x for x in items['train'] if not x[1]]
        obj = [x for x in items['train'] if x[1]]
        keep = min(len(bg), round(args.bg_ratio * len(obj) / (1 - args.bg_ratio)))
        items['train'] = obj + random.sample(bg, keep)
        print(f'  ảnh nền trong train: giữ {keep}/{len(bg)}')

    prefix = f'{tag}_{Path(root).resolve().name}'
    for sp, lst in items.items():
        for img, lines in lst:
            for r in range(args.repeat_own if tag == 'own' and sp == 'train' else 1):
                name = f'{prefix}_{Path(img).stem}' + (f'_rep{r}' if r else '')
                dests = [(out / 'images' / sp, out / 'labels' / sp)]
                if sp == 'test':
                    dests.append((out / f'test_{tag}' / 'images', out / f'test_{tag}' / 'labels'))
                for di, dl in dests:
                    di.mkdir(parents=True, exist_ok=True)
                    dl.mkdir(parents=True, exist_ok=True)
                    shutil.copy(img, di / (name + Path(img).suffix))
                    (dl / (name + '.txt')).write_text('\n'.join(lines))
    print('  ảnh :', {k: len(v) for k, v in items.items()})
    print('  box :', dict(Counter(CLASSES[int(ln[0])] for v in items.values() for _, ls in v for ln in ls)))


for d in args.public:
    add(d, 'public')
for d in args.own:
    add(d, 'own')
for sp in ('train', 'val', 'test'):
    n = len(os.listdir(out / 'images' / sp)) if (out / 'images' / sp).exists() else 0
    print(f'{sp}: {n} ảnh')
    if n == 0:
        print(f'CẢNH BÁO: tập {sp} rỗng')
yaml.safe_dump({'path': str(out), 'train': 'images/train', 'val': 'images/val', 'test': 'images/test',
                'names': dict(enumerate(CLASSES))}, open(out / 'ppe4.yaml', 'w'), sort_keys=False)
print(f'-> {out}/ppe4.yaml')
