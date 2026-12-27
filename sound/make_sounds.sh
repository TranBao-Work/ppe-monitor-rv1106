#!/bin/bash
# Tạo file âm thanh cảnh báo cho DFPlayer Mini (tiếng Việt, edge-tts) -> sound/<thư mục ra>/000N.mp3
# Cần: edge-tts (pip install edge-tts, gọi dịch vụ TTS online của Microsoft) và ffmpeg.
# Dùng: ./make_sounds.sh [giọng] [thư mục ra]   (mặc định vi-VN-NamMinhNeural, ./mp3)
# Tùy chọn qua biến môi trường:
#   RATE=+15%    tốc độ đọc          PITCH=-8Hz   cao độ (âm = trầm hơn)
#   CHIME=bip       âm báo trước câu cảnh báo (không thêm vào câu "sẵn sàng"):
#                   dingdong (2 nốt chuông đi xuống, kiểu nhà ga) | 3not (C–E–G đi lên) | bip (2 tiếng bíp mềm)
#                   | alarm (chuông báo động 3 nhịp) | 0 (không có)
#   PA=1         lọc kiểu loa phóng thanh: cắt trầm, nhấn 2–4 kHz cho rõ và sắc
set -e
cd "$(dirname "$0")"
VOICE=${1:-vi-VN-NamMinhNeural}
OUT=${2:-mp3}
EDGE_TTS=${EDGE_TTS:-edge-tts}
RATE=${RATE:-+15%}
PITCH=${PITCH:--8Hz}
CHIME=${CHIME:-bip}
PA=${PA:-1}
mkdir -p "$OUT"
# Số file = số bài mà ppe_app gửi cho DFPlayer (lệnh 0x12: phát /mp3/NNNN.mp3). File cuối là câu "sẵn sàng".
TEXTS=(
  "Cảnh báo, yêu cầu đội mũ bảo hộ."
  "Cảnh báo, yêu cầu mặc áo phản quang."
  "Cảnh báo, yêu cầu đội mũ bảo hộ và mặc áo phản quang."
  "Hệ thống giám sát an toàn đã sẵn sàng."
)
LAST=$((${#TEXTS[@]} - 1))
TMP=$(mktemp -d)
# Nốt chuông: cơ bản + họa âm 2, 3, tắt dần (âm sắc chuông/đàn), bắt đầu tại giây s
bell() { echo "gte(t,$2)*exp(-4*(t-$2))*(sin(2*PI*$1*(t-$2))+0.4*sin(4*PI*$1*(t-$2))+0.15*sin(6*PI*$1*(t-$2)))"; }
# Tiếng bíp 1 kHz dài 0.12 s, sườn lên/xuống mềm để không lách cách
beep() { echo "gte(t,$1)*lt(t,$1+0.12)*min(1,(t-$1)/0.01)*min(1,($1+0.12-t)/0.03)*sin(2*PI*1000*(t-$1))"; }
case "$CHIME" in
  dingdong) EXPR="$(bell 659.25 0)+$(bell 523.25 0.45)"; DUR=1.3 ;;
  3not)     EXPR="$(bell 523.25 0)+$(bell 659.25 0.2)+$(bell 783.99 0.4)"; DUR=1.25 ;;
  bip)      EXPR="$(beep 0)+$(beep 0.2)"; DUR=0.4 ;;
  alarm|1)  EXPR="sin(2*PI*if(lt(mod(t,0.3),0.15),1047,1397)*t)*lt(mod(t,0.15),0.13)"; DUR=0.9 ;;
  *)        EXPR="" ;;
esac
# Đưa đỉnh của một file wav về mức $2 dB
norm() {
  local peak=$(ffmpeg -hide_banner -i "$1" -af volumedetect -f null - 2>&1 | sed -n 's/.*max_volume: \(-*[0-9.]*\) dB/\1/p')
  local gain=$(LC_ALL=C awk -v p="$peak" -v t="$2" 'BEGIN { printf "%.2f", t - p }')
  ffmpeg -loglevel error -y -i "$1" -af "volume=${gain}dB" "$1.n.wav" && mv "$1.n.wav" "$1"
}
if [ -n "$EXPR" ]; then
  ffmpeg -loglevel error -y -f lavfi -i "aevalsrc='0.3*($EXPR)':d=$DUR:s=44100" \
    -af "afade=t=out:st=$(LC_ALL=C awk -v d=$DUR 'BEGIN{print d-0.05}'):d=0.05,apad=pad_dur=0.15" -ac 1 "$TMP/chime.wav"
  norm "$TMP/chime.wav" -4   # chuông nhỏ hơn giọng 3 dB: giọng nói vẫn là phần nổi bật
fi
FX=""
[ "$PA" = 1 ] && FX="highpass=f=250,equalizer=f=3000:t=q:w=1:g=5,acompressor=threshold=-18dB:ratio=4:attack=5:release=80,"
for i in "${!TEXTS[@]}"; do
  n=$(printf "%04d" $((i + 1)))
  "$EDGE_TTS" --voice "$VOICE" --rate="$RATE" --pitch="$PITCH" --text "${TEXTS[$i]}" --write-media "$TMP/$n.mp3" >/dev/null
  # Cắt khoảng lặng TTS ở hai đầu, lọc (nếu PA=1), chèn chuông (trừ câu "sẵn sàng")
  TRIM="silenceremove=start_periods=1:start_threshold=-45dB"
  ffmpeg -loglevel error -y -i "$TMP/$n.mp3" -af "$TRIM,areverse,$TRIM,areverse,${FX}anull" -ac 1 -ar 44100 "$TMP/v.wav"
  norm "$TMP/v.wav" -1
  if [ -n "$EXPR" ] && [ "$i" -lt "$LAST" ]; then
    ffmpeg -loglevel error -y -i "$TMP/chime.wav" -i "$TMP/v.wav" -filter_complex "[0][1]concat=n=2:v=0:a=1" "$TMP/$n.wav"
  else
    cp "$TMP/v.wav" "$TMP/$n.wav"
  fi
  # Giọng đã chuẩn hóa đỉnh -1 dB (loudnorm không chạy đúng với đoạn < 3 s): mọi file to bằng nhau, đủ to cho loa nhỏ.
  # 0.3 s im lặng đầu (mạch khuếch đại của DFPlayer hay nuốt mất âm đầu), 0.15 s cuối; mono 44.1 kHz, CBR 128k, bỏ ID3
  ffmpeg -loglevel error -y -i "$TMP/$n.wav" -af "adelay=300,apad=pad_dur=0.15" \
    -ac 1 -ar 44100 -b:a 128k -map_metadata -1 -id3v2_version 0 -write_xing 0 "$OUT/$n.mp3"
  echo "$OUT/$n.mp3  <- ${TEXTS[$i]}"
done
rm -rf "$TMP"
