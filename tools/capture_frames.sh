#!/bin/bash
# Chụp khung hình từ camera SC3336 (luồng RTSP của rkipc) qua adb forward.
# Usage: tools/capture_frames.sh [giây=120] [fps=2] [thư_mục=data/capture] [rot180=0]
#   rot180=1: xoay 180° (khi camera lắp ngược, để ảnh khớp hướng app sẽ thấy)
set -e
cd "$(dirname "$0")/.."
DUR=${1:-120}; FPS=${2:-2}; OUT=${3:-data/capture}; ROT=${4:-0}
URL=rtsp://127.0.0.1:8554/live/0

[ "$(adb get-state 2>/dev/null)" = "device" ] || { echo "Board chưa kết nối (adb)"; exit 1; }
adb shell 'pidof rkipc >/dev/null' || { echo "rkipc không chạy (ppe_app đang giữ camera?). Chạy: ppe_app/deploy.sh autostart off, khởi động lại board rồi thử lại"; exit 1; }
adb forward tcp:8554 tcp:554 >/dev/null

VF="fps=$FPS"
[ "$ROT" = "1" ] && VF="$VF,hflip,vflip"
mkdir -p "$OUT"
START=$(ls "$OUT" | wc -l)
TAG=$(date +%m%d_%H%M%S)
echo "Ghi ${DUR}s, ${FPS} khung/giây -> $OUT (đang có $START ảnh). Ctrl+C để dừng sớm."
# -ss 4: bỏ 4 s đầu. ffmpeg bắt vào giữa chuỗi khung, trước khung khóa (I-frame) đầu tiên, nên vài ảnh đầu
# chỉ còn phần chuyển động trên nền xám
ffmpeg -hide_banner -loglevel error -rtsp_transport tcp -i "$URL" -ss 4 -t "$DUR" -vf "$VF" -q:v 2 \
    "$OUT/sc3336_${TAG}_%04d.jpg" || true
N=$(( $(ls "$OUT" | wc -l) - START ))
echo "Xong: +$N ảnh (tổng $(ls "$OUT" | wc -l)) trong $OUT"

# Ảnh tổng hợp để xem nhanh (lấy đều 16 ảnh của lần chụp này)
LIST=$(mktemp)
ls "$OUT"/sc3336_${TAG}_*.jpg 2>/dev/null | awk -v n="$N" 'BEGIN{s=int(n/16); if(s<1)s=1} (NR-1) % s == 0' \
    | head -16 | xargs -r realpath | sed "s|^|file '|; s|$|'|" > "$LIST"
if [ -s "$LIST" ]; then
    ffmpeg -hide_banner -loglevel error -f concat -safe 0 -i "$LIST" \
        -vf "scale=480:-1,tile=4x4" -frames:v 1 -y "$OUT/../contact_${TAG}.jpg" \
        && echo "Ảnh tổng hợp: $OUT/../contact_${TAG}.jpg"
fi
rm -f "$LIST"
