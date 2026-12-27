#!/bin/bash
# Tải các thành phần bên thứ ba cần để biên dịch ppe_app vào third_party/ (khoảng 400 MB trên đĩa).
# Các thành phần này không nằm trong repo vì có giấy phép riêng, xem THIRD_PARTY.md.
# Mọi thứ được ghim đúng phiên bản đã kiểm chứng. Chạy lại nhiều lần được, phần đã có thì bỏ qua.
set -e
cd "$(dirname "$0")"
mkdir -p third_party && cd third_party

SDK_COMMIT=824b817f889c2cbff1d48fcdb18ab494a68f69d1
EX_COMMIT=55178250c05542b156ac94c8c08cecef46589abf
RKNN_URL=https://raw.githubusercontent.com/airockchip/rknn-toolkit2/v2.3.2/rknpu2/runtime/Linux/librknn_api

# fetch_repo <thư mục> <url> <commit> <đường dẫn cần lấy...>: chỉ tải đúng commit và đúng thư mục
fetch_repo() {
    local dir=$1 url=$2 commit=$3; shift 3
    [ -f "$dir/.done" ] && { echo "[có sẵn] $dir"; return; }
    echo "[tải]    $dir"
    rm -rf "$dir"
    git init -q "$dir"
    git -C "$dir" remote add origin "$url"
    git -C "$dir" sparse-checkout set --cone "$@"
    git -C "$dir" fetch -q --depth 1 --filter=blob:none origin "$commit"
    git -C "$dir" -c advice.detachedHead=false checkout -q FETCH_HEAD
    touch "$dir/.done"
}

# fetch_file <đích> <url> <sha256>
fetch_file() {
    if ! echo "$3  $1" | sha256sum -c --status 2>/dev/null; then
        echo "[tải]    $1"
        mkdir -p "$(dirname "$1")"
        curl -fsSL "$2" -o "$1"
        echo "$3  $1" | sha256sum -c --status || { echo "Sai mã băm: $1"; rm -f "$1"; exit 1; }
    else
        echo "[có sẵn] $1"
    fi
}

# 1. Bộ biên dịch chéo uClibc của Luckfox SDK
fetch_repo luckfox-pico https://github.com/LuckfoxTECH/luckfox-pico.git $SDK_COMMIT \
    tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf

# 2. Header + thư viện rockit, rkaiq, RGA, RTSP, OpenCV cho RV1106
fetch_repo luckfox_pico_rkmpi_example https://github.com/LuckfoxTECH/luckfox_pico_rkmpi_example.git $EX_COMMIT \
    include lib/uclibc example/luckfox_pico_rtsp_opencv

# 3. Runtime NPU 2.3.2. Bản 1.6.0 đi kèm firmware chạy sai khối attention của YOLO26
fetch_file rknpu2_232/librknnmrt.so $RKNN_URL/armhf-uclibc/librknnmrt.so \
    5dcaf6201a019b24d99bb05560b79a1a53fdf81451b89e0ada541ccf31cd3e84
fetch_file rknpu2_232/rknn_api.h $RKNN_URL/include/rknn_api.h \
    c48e11a6f41b451a5fd1e4ad774ea60252d3d94f78bee9b21ea3d21b21deba9a

# 4. Hàm khởi tạo VI/VENC của Luckfox, sửa vi_chn_init để chọn được số buffer và depth (kênh 1080p cần 3 và 2)
SRC=luckfox_pico_rkmpi_example/example/luckfox_pico_rtsp_opencv
mkdir -p luckfox_mpi
sed -e 's/^int vi_chn_init(int channelId, int width, int height) {/int vi_chn_init(int channelId, int width, int height, int buf_cnt, int depth) {/' \
    -e '/^\tint buf_cnt = 2;/d' -e 's/u32Depth = 2;/u32Depth = depth;/' $SRC/src/luckfox_mpi.cc > luckfox_mpi/luckfox_mpi.cc
sed -e 's/^int vi_chn_init(int channelId, int width, int height);/int vi_chn_init(int channelId, int width, int height, int buf_cnt = 2, int depth = 2);/' \
    $SRC/include/luckfox_mpi.h > luckfox_mpi/luckfox_mpi.h
grep -q 'u32Depth = depth;' luckfox_mpi/luckfox_mpi.cc && grep -q 'int depth = 2' luckfox_mpi/luckfox_mpi.h \
    || { echo "Không sửa được luckfox_mpi, mã gốc đã thay đổi?"; exit 1; }

echo "Xong. Tiếp theo: ppe_app/build.sh"
