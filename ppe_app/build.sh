#!/bin/bash
# Biên dịch chéo cho board. Kết quả: build/ppe_app, build/bench_npu
set -e
cd "$(dirname "$0")"
[ -f ../third_party/luckfox_mpi/luckfox_mpi.cc ] || { echo "Chưa có third_party/, chạy ./setup.sh ở thư mục gốc trước"; exit 1; }
cmake -S . -B build >/dev/null
cmake --build build -j"$(nproc)"
ls -la build/ppe_app build/bench_npu
