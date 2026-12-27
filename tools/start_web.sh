#!/bin/bash
# Mở dashboard giám sát của board và trang quản lý (server nhận ảnh bằng chứng) trên laptop.
#
#   tools/start_web.sh            kiểm tra mạng, chạy server quản lý, mở 2 trang trên trình duyệt
#   tools/start_web.sh --no-open  không tự mở trình duyệt
#
# Đổi địa chỉ: HOST=192.168.1.10 BOARD=192.168.1.50 tools/start_web.sh
# Ctrl+C để tắt server quản lý (dashboard nằm trên board, vẫn chạy).
#
# Dashboard: http://10.42.0.93:8080 qua dây LAN; không có LAN thì qua USB (adb forward) -> http://localhost:8080
# Quản lý:   http://10.42.0.1:5000, cần dây LAN vì board gửi ảnh về địa chỉ này
set -u
cd "$(dirname "$0")/.."
HOST=${HOST:-10.42.0.1}      # IP cổng LAN của laptop (NetworkManager chế độ chia sẻ thường cấp địa chỉ này)
BOARD=${BOARD:-10.42.0.93}   # IP board, đặt bằng: ppe_app/deploy.sh ip 10.42.0.93
PORT=5000
OPEN=1
[ "${1:-}" = --no-open ] && OPEN=0

ok()   { printf '  [OK]  %s\n' "$*"; }
warn() { printf '  [!]   %s\n' "$*"; }
has_ip() { ip -4 addr 2>/dev/null | grep -q "inet $HOST/"; }
listening() { ss -ltn 2>/dev/null | grep -q "$HOST:$PORT "; }

echo "== Mạng LAN laptop <-> board"
LAN=0
if has_ip; then
    ok "Laptop $HOST"
    for _ in 1 2 3; do ping -c1 -W1 $BOARD >/dev/null 2>&1 && { LAN=1; break; }; sleep 1; done
    [ $LAN = 1 ] && ok "Thấy board $BOARD" || warn "Không ping được board $BOARD (board đang khởi động, hoặc chưa đặt IP: ppe_app/deploy.sh ip $BOARD)"
else
    warn "Laptop chưa có IP $HOST (chưa cắm dây LAN, hoặc cổng LAN chưa ở chế độ chia sẻ): dashboard sẽ đi qua USB, trang quản lý chỉ xem được ảnh cũ, board không gửi ảnh mới được."
fi

echo "== Dashboard giám sát (chạy trên board)"
DASH=""
if [ $LAN = 1 ] && curl -s -m 2 -o /dev/null "http://$BOARD:8080/api/stats"; then
    DASH="http://$BOARD:8080"
elif [ "$(adb get-state 2>/dev/null)" = device ]; then
    adb forward tcp:8080 tcp:8080 >/dev/null
    for _ in 1 2 3; do curl -s -m 2 -o /dev/null http://localhost:8080/api/stats && { DASH="http://localhost:8080"; break; }; sleep 2; done
    [ -n "$DASH" ] || warn "Đã nối USB nhưng ppe_app chưa trả lời (vừa bật board thì chờ khoảng 20 s rồi chạy lại)."
else
    warn "Không thấy board qua LAN lẫn USB."
fi
[ -n "$DASH" ] && ok "$DASH"

echo "== Trang quản lý (chạy trên laptop)"
SERVER_PID=""
MGR="http://$HOST:$PORT"
if listening; then
    ok "Server đã chạy sẵn: $MGR"
elif has_ip; then
    python3 server/evidence_server.py --host $HOST --port $PORT --keep-days 7 &
    SERVER_PID=$!
    for _ in 1 2 3 4 5; do listening && break; sleep 1; done
    listening && ok "$MGR" || { warn "Server không khởi động được, xem lỗi ở trên."; SERVER_PID=""; }
else
    # Không có LAN: vẫn mở để xem lại ảnh cũ, chỉ nghe trên máy này
    MGR="http://127.0.0.1:$PORT"
    python3 server/evidence_server.py --host 127.0.0.1 --port $PORT --keep-days 7 &
    SERVER_PID=$!
    sleep 1
    ok "$MGR (chỉ xem ảnh cũ)"
fi

if [ $OPEN = 1 ]; then
    [ -n "$DASH" ] && xdg-open "$DASH" >/dev/null 2>&1 &
    xdg-open "$MGR" >/dev/null 2>&1 &
fi

if [ -n "$SERVER_PID" ]; then
    trap 'echo; echo "Tắt server quản lý."; kill $SERVER_PID 2>/dev/null; exit 0' INT TERM
    echo
    echo "Đang chạy. Ctrl+C để tắt server quản lý."
    wait $SERVER_PID
fi
