# Thành phần bên thứ ba và giấy phép

## Quyền bổ sung cho việc liên kết

Additional permission under GNU AGPL version 3 section 7:

If you modify this Program, or any covered work, by linking or combining it with the Rockchip RKNN runtime (librknnmrt), Rockchip media and camera libraries (rockit, rkaiq, rockchip_mpp, librga, rockiva, sample_comm, rtsp) or the Luckfox example helper code (or a modified version of those libraries), containing parts covered by the terms of their respective licenses, the licensors of this Program grant you additional permission to convey the resulting work. This permission applies only to the parts of this Program written by its authors.

## Không nằm trong repo, `setup.sh` tải về từ nguồn gốc

| Thành phần | Nguồn | Giấy phép |
|---|---|---|
| `librknnmrt.so`, `rknn_api.h` 2.3.2 | [airockchip/rknn-toolkit2](https://github.com/airockchip/rknn-toolkit2) | [RKNN SDK License](https://github.com/airockchip/rknn-toolkit2/blob/master/LICENSE) của Rockchip, không phải mã nguồn mở |
| Header và thư viện rockit, rkaiq, RGA, RTSP, OpenCV; `luckfox_mpi.*` | [LuckfoxTECH/luckfox_pico_rkmpi_example](https://github.com/LuckfoxTECH/luckfox_pico_rkmpi_example) | Repo gốc không ghi giấy phép chung; từng thư viện theo giấy phép riêng |
| Bộ biên dịch chéo GCC 8.3 uClibc | [LuckfoxTECH/luckfox-pico](https://github.com/LuckfoxTECH/luckfox-pico) | GPL và giấy phép của từng thành phần |

Vì các thành phần này có điều khoản riêng, hãy đọc chúng trước khi phân phối file nhị phân đã biên dịch.

## Dùng để tạo ra model

| Thành phần | Giấy phép |
|---|---|
| [Ultralytics YOLO26](https://github.com/ultralytics/ultralytics) (mã huấn luyện, trọng số khởi tạo) | AGPL-3.0. [Theo Ultralytics](https://www.ultralytics.com/license), model tự huấn luyện cũng thuộc AGPL-3.0 |
| [Construction Site Safety](https://universe.roboflow.com/roboflow-universe-projects/construction-site-safety), Roboflow Universe | Xem mục License trên trang dataset. Repo không chứa ảnh của dataset |

## Dịch vụ

`sound/make_sounds.sh` gọi dịch vụ đọc văn bản của Microsoft Edge qua [edge-tts](https://github.com/rany2/edge-tts). File âm thanh tạo ra không nằm trong repo.
