#!/bin/bash
# Quản lý ppe_app trên board qua adb.
#   ./deploy.sh push          đẩy file chạy, model, runtime 2.3.2, www/, S99ppe lên board
#   ./deploy.sh restart       push + khởi động lại board -> S99ppe tự chạy app (cách cập nhật an toàn)
#   ./deploy.sh start [..]    chạy app ngay (khi chưa chạy), tham số thêm truyền cho ppe_app
#   ./deploy.sh log [N]       xem N dòng log cuối
#   ./deploy.sh web           adb forward cổng 8080 -> mở http://localhost:8080
#   ./deploy.sh args "--gpio" lưu tham số cho lần tự chạy sau
#   ./deploy.sh autostart on|off   bật/tắt tự chạy khi khởi động
# KHÔNG dừng app bằng kill khi board đang chạy: thoát app (giải phóng VI/VENC) từng làm board treo.
set -e
cd "$(dirname "$0")"
ROOT=$(cd .. && pwd)
DST=/root/ppe_app
# adb shell của board luôn trả mã 0 -> kiểm tra bằng nội dung in ra
on_board() { adb shell "$1 && echo __yes" 2>/dev/null | grep -q __yes; }

push() {
    [ -f build/ppe_app ] || ./build.sh
    adb shell "mkdir -p $DST/model $DST/lib $DST/www"
    adb push build/ppe_app $DST/ >/dev/null
    adb push model/ppe.rknn $DST/model/ >/dev/null
    adb push "$ROOT/third_party/rknpu2_232/librknnmrt.so" $DST/lib/ >/dev/null
    adb push www/. $DST/www/ >/dev/null
    adb push scripts/S99ppe /etc/init.d/S99ppe >/dev/null
    adb shell "chmod +x $DST/ppe_app /etc/init.d/S99ppe; sync"
    echo "đã đẩy lên $DST và /etc/init.d/S99ppe"
}

wait_ready() {
    for i in $(seq 1 60); do
        on_board "grep -q 'đang chạy' /tmp/ppe_app.log" && { echo "ppe_app đã chạy"; web; return 0; }
        sleep 1
    done
    echo "chưa thấy app sẵn sàng sau 60 s:"; log
    return 1
}

reboot_board() {
    adb shell "sync; reboot -f" >/dev/null 2>&1 || true   # -f: không chạy script dừng, khởi động lại ngay
    sleep 5
    for i in $(seq 1 40); do [ "$(adb get-state 2>/dev/null)" = device ] && break; sleep 2; done
    echo "board đã khởi động lại"
}

start() {
    on_board "pidof ppe_app >/dev/null" && { echo "ppe_app đang chạy"; web; return 0; }
    # Tiến trình nền chạy qua adb shell chết khi phiên adb đóng: tách bằng setsid và giữ phiên mở tới khi app đã lên
    adb shell "rm -f $DST/disabled; sync; (setsid nohup /etc/init.d/S99ppe start >/dev/null 2>&1 </dev/null &); sleep 6" >/dev/null
    wait_ready
}

log() { adb shell "grep -vE 'POC|DEBUG|cmpi|MpiAdapter|RKVi|RTIsp|RTDevice|CAMHW' /tmp/ppe_app.log | tail -${1:-25}"; }

web() {
    adb forward tcp:8080 tcp:8080 >/dev/null
    echo "Dashboard: http://localhost:8080   (RTSP: adb forward tcp:8554 tcp:554 -> rtsp://127.0.0.1:8554/live/0)"
}

case "${1:-}" in
    push) push ;;
    restart) push; reboot_board; wait_ready ;;
    start) start ;;
    log) log "${2:-25}" ;;
    web) web ;;
    args) adb shell "echo '${2:-}' > $DST/args"; echo "tham số tự chạy: '${2:-}'" ;;
    ip) adb shell "echo '${2:-}' > $DST/eth_ip; ifconfig eth0 ${2:-} netmask 255.255.255.0 up"; echo "IP cổng LAN: ${2:-}" ;;
    autostart)  # phải sync: người dùng rút nguồn ngay sau lệnh này, thay đổi chưa ghi xuống flash sẽ mất
        if [ "${2:-}" = off ]; then adb shell "touch $DST/disabled; sync"; echo "đã tắt tự chạy (rkipc chạy như cũ sau khi khởi động lại)"
        else adb shell "rm -f $DST/disabled; sync"; echo "đã bật tự chạy"; fi ;;
    *) sed -n '2,11p' "$0"; exit 1 ;;
esac
