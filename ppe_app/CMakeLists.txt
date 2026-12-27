# Build ppe_app cho Luckfox Pico (RV1106, uClibc) bằng toolchain của SDK. Dùng qua build.sh.
# Cần chạy ../setup.sh một lần trước để tải third_party/.
cmake_minimum_required(VERSION 3.10)

get_filename_component(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/.. ABSOLUTE)
set(SDK ${ROOT}/third_party/luckfox-pico)
set(EX ${ROOT}/third_party/luckfox_pico_rkmpi_example)   # header + thư viện rockit/rkaiq/rtsp/opencv
set(RKNN232 ${ROOT}/third_party/rknpu2_232)               # runtime 2.3.2 (toolkit 1.6.0 sinh mã sai cho C2PSA)
set(TC ${SDK}/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/bin/arm-rockchip830-linux-uclibcgnueabihf-)
set(CMAKE_C_COMPILER ${TC}gcc)
set(CMAKE_CXX_COMPILER ${TC}g++)
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

project(ppe_app C CXX)
set(CMAKE_CXX_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(OpenCV_DIR ${EX}/lib/uclibc/lib/cmake/opencv4)
find_package(OpenCV REQUIRED)
find_package(Threads REQUIRED)

file(GLOB SRC ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc)
add_executable(ppe_app ${SRC} ${ROOT}/third_party/luckfox_mpi/luckfox_mpi.cc)
# Không thêm -DROCKIVA... như CMake của ví dụ Luckfox: ở đó các cờ này khai báo sau add_executable nên không có tác dụng
target_compile_options(ppe_app PRIVATE -Wall -Wno-unused-result)
target_include_directories(ppe_app PRIVATE
    ${RKNN232}                                     # rknn_api.h 2.3.2 phải đứng trước bản trong EX
    ${ROOT}/third_party/luckfox_mpi
    ${OpenCV_INCLUDE_DIRS}
    ${EX}/include ${EX}/include/librga
    ${EX}/include/rkaiq ${EX}/include/rkaiq/uAPI2 ${EX}/include/rkaiq/common ${EX}/include/rkaiq/xcore
    ${EX}/include/rkaiq/algos ${EX}/include/rkaiq/iq_parser ${EX}/include/rkaiq/iq_parser_v2
    ${EX}/include/rkaiq/smartIr)
target_link_directories(ppe_app PRIVATE ${EX}/lib/uclibc)
target_link_libraries(ppe_app ${OpenCV_LIBS} ${RKNN232}/librknnmrt.so
    rockiva sample_comm rockit rockchip_mpp rkaiq rtsp rga Threads::Threads)

# Đo riêng tốc độ NPU và dump output, dùng cho training/eval_on_board.py
add_executable(bench_npu ${CMAKE_CURRENT_SOURCE_DIR}/bench/bench_npu.c)
target_compile_options(bench_npu PRIVATE -Wall -Wno-unused-result)
target_include_directories(bench_npu PRIVATE ${RKNN232})
target_link_libraries(bench_npu ${RKNN232}/librknnmrt.so Threads::Threads)
