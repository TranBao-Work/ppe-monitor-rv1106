# Giám sát mũ bảo hộ và áo phản quang trên RV1106

🏆 **Giải Nhì, Edge AI Design Challenge 2026** (Khoa Điện – Điện tử, Trường Đại học Công nghệ Kỹ thuật TP. Hồ Chí Minh)

Thiết bị đặt ở lối vào công trường, tự phát hiện người **không đội mũ bảo hộ** hoặc **không mặc áo phản quang** và nhắc ngay tại chỗ bằng đèn và giọng nói. Toàn bộ suy luận chạy trên board Luckfox Pico Max (Rockchip RV1106, 1 nhân CPU, NPU 1 TOPS), không cần mạng.

> **English summary.** Second Prize, Edge AI Design Challenge 2026 (HCM-UTE). Real-time PPE (helmet / hi-vis vest) monitoring running fully on a Luckfox Pico Max (RV1106, single Cortex-A7, 1 TOPS NPU). YOLO26n INT8 at 512×288, 30 FPS end to end, 0.578 W, 13 MB RAM. Includes the C++ application, trained model (ONNX + RKNN), training/quantization scripts, web dashboard and an evidence server. Quick start: `./setup.sh && ./ppe_app/build.sh && ./ppe_app/deploy.sh restart`. Docs and code comments are in Vietnamese. License: AGPL-3.0.

| Thiết bị | Dashboard do board phục vụ |
|---|---|
| ![Thiết bị](docs/images/thiet_bi.jpg) | ![Dashboard](docs/images/dashboard.png) |

## Tính năng

- **Phát hiện 4 lớp** `person`, `helmet`, `no_helmet`, `vest` bằng YOLO26n INT8 trên NPU, không cần NMS. Mũ lưỡi trai, mũ vải được tính là `no_helmet`.
- **Cảnh báo tại chỗ** bằng LED và câu nói đúng loại vi phạm, có nút tắt loa 30 giây.
- **Vạch ảo:** người đã bị nhắc mà vẫn đi qua vạch thì board cắt ảnh riêng người đó và gửi về server nội bộ. Mất mạng thì ảnh nằm chờ (tối đa 30 ảnh trên RAM) rồi tự gửi lại.
- **Dashboard web** chạy trên board: video có box, FPS, độ trễ từng bước, CPU, RAM, nhiệt độ. Có thêm luồng RTSP.
- **Chế độ chờ:** vắng người thì NPU chỉ chạy 4 khung/giây, giảm 35.6% công suất.

## Kết quả đo trên board

| Tốc độ toàn pipeline | NPU mỗi khung | RAM ứng dụng | Công suất (giám sát / chờ) | mAP50, ảnh công khai (CSS) |
|---|---|---|---|---|
| 30 FPS (giới hạn camera) | 31.7 ms | 13.0 MB | 0.578 W / 0.372 W | 0.615 |

Cách đo, hiệu quả từng bước tối ưu và các hạn chế: [docs/ket_qua.md](docs/ket_qua.md).

## Kiến trúc

```mermaid
flowchart LR
  cam[Camera SC3336] --> isp[ISP: thu nhỏ 512×288]
  isp --> rga[RGA: đổi màu, ghi thẳng vào NPU]
  rga --> npu[NPU: YOLO26n INT8]
  npu --> rule[CPU: giải mã, xét vi phạm]
  rule --> out[LED, loa]
  rule -. luồng riêng .-> draw[Vẽ box] --> venc[VENC] --> web[Dashboard, RTSP]
  isp --> hi[Kênh 1080p] --> crop[RGA cắt người, nén JPEG]
  rule -- qua vạch ảo --> crop --> srv[Server nội bộ]
```

## Cần có

- Board **Luckfox Pico Max** (RV1106G3), firmware Buildroot của Luckfox (đã thử với bản `Luckfox_Pico_Pro_Max_Flash_250607`), camera **SC3336**.
- Máy tính Linux x86-64 có `git`, `curl`, `cmake`, `make`, `adb`.
- Tùy chọn: LED, nút nhấn, DFPlayer Mini và loa. Sơ đồ đấu dây: [docs/phan_cung.md](docs/phan_cung.md). Chưa có linh kiện vẫn chạy được, xem trên dashboard.

## Chạy nhanh

```bash
./setup.sh                    # tải bộ biên dịch, thư viện, runtime NPU (khoảng 400 MB), chỉ cần một lần
./ppe_app/build.sh            # biên dịch chéo
./ppe_app/deploy.sh restart   # đẩy lên board qua adb, khởi động lại, ứng dụng tự chạy
```

Mở <http://localhost:8080>. Model đã lượng tử hóa có sẵn ở `ppe_app/model/ppe.rknn`, không cần huấn luyện lại.

`deploy.sh` cài `/etc/init.d/S99ppe`, nên từ đó ứng dụng tự chạy mỗi khi cấp nguồn, thay cho `rkipc` của firmware. Tắt: `ppe_app/deploy.sh autostart off`.

> **Đừng `kill` ứng dụng khi board đang chạy.** Giải phóng camera lúc thoát từng làm board treo, phải rút nguồn. Luôn cập nhật bằng `deploy.sh restart`.

### Bật thêm chức năng

Tham số được lưu trên board và dùng cho mỗi lần khởi động:

```bash
./ppe_app/deploy.sh args "--gpio --voice --line 512,284,250,233 --report 10.42.0.1:5000"
./ppe_app/deploy.sh restart
```

| Tham số | Ý nghĩa |
|---|---|
| `--gpio` | Bật LED và nút nhấn |
| `--voice` | Bật giọng nói qua DFPlayer (`--voice-volume 0-30`, mặc định 20) |
| `--line X1,Y1,X2,Y2` | Vạch ảo, tọa độ trên khung 512×288. **Phải chỉnh theo chỗ đặt camera.** Mũi tên trên video chỉ chiều "đi vào", `--line-flip` để đổi chiều |
| `--report HOST:PORT` | Gửi ảnh người phớt lờ cảnh báo về server |
| `--warn-grace S` | Phải vi phạm bao nhiêu giây mới tính là phớt lờ (mặc định 2) |
| `--conf X` | Ngưỡng điểm tin cậy (mặc định 0.35) |
| `--min-person-h`, `--min-head-px` | Bỏ qua người, đầu quá nhỏ (mặc định 80 và 7 px) |
| `--idle-fps N` | Tốc độ ở chế độ chờ, 0 = luôn chạy toàn tốc độ (mặc định 4) |

Danh sách đầy đủ nằm trong [ppe_app/src/main.cc](ppe_app/src/main.cc). Số liệu dạng JSON: `GET /api/stats`. Video: `/stream.mjpg` hoặc `rtsp://<board>:554/live/0`.

### Nhận ảnh trên máy quản lý

Nối dây LAN giữa board và máy tính, đặt cổng LAN của máy tính ở chế độ chia sẻ (NetworkManager: *Shared to other computers*, địa chỉ thường là `10.42.0.1`), rồi:

```bash
./ppe_app/deploy.sh ip 10.42.0.93   # đặt IP cho board, lưu lại qua các lần khởi động
tools/start_web.sh                  # chạy server và mở hai trang web
```

Server chỉ dùng thư viện chuẩn của Python. **Ảnh tự xóa sau 7 ngày**, kể cả ngay lúc khởi động server, đổi bằng `--keep-days`. Server không có đăng nhập, chỉ dùng trong mạng nội bộ.

## Điều kiện vi phạm

- **Thiếu mũ:** có box `no_helmet` trong ít nhất 3/5 khung gần nhất.
- **Thiếu áo:** có người mà nửa trên box không có `vest`, trong ít nhất 12/15 khung. Cần nhiều khung hơn vì đây là suy ra từ việc *không thấy* áo. Người chạm mép trái hoặc phải khung hình không bị xét.
- Cảnh báo tắt sau 1 giây không còn vi phạm.

Sửa ở [ppe_app/src/rules.h](ppe_app/src/rules.h), kiểm thử trên PC không cần board: `ppe_app/tests/run.sh`.

## Huấn luyện với dữ liệu của bạn

Nên thêm ảnh từ chính nơi lắp đặt, vì model chưa thấy nhiều bối cảnh công trường. Các lệnh sau chạy trong `training/`, bước huấn luyện nên dùng GPU (Colab T4 là đủ).

```bash
pip install -r requirements.txt     # Python 3.10, Linux

# 1. Gộp dataset (YOLO export của Roboflow, đã giải nén) về 4 lớp
python prepare_dataset.py --public ../data/css --own ../data/my_dataset --out ../data/ppe4

# 2. Huấn luyện, xuất ONNX đã tách head
python train.py --data ../data/ppe4/ppe4.yaml
python export_onnx.py --weights runs/ppe4/weights/best.pt --out ../models/ppe4_512x288.onnx --check ../data/ppe4/images/test

# 3. Lượng tử hóa INT8 (200–350 ảnh hiệu chỉnh, không cần nhãn) và đo mAP trên simulator
python convert_rknn.py --onnx ../models/ppe4_512x288.onnx --calib ../data/calib \
    --test ../data/ppe4/test_public/images --out ../ppe_app/model/ppe.rknn

# 4. Đưa lên board, đo lại trên NPU thật
../ppe_app/deploy.sh restart
python eval_on_board.py --models ../ppe_app/model/ppe.rknn --test ../data/ppe4/test_public --out board_eval.txt
```

- **Dữ liệu công khai đã dùng:** [Construction Site Safety](https://universe.roboflow.com/roboflow-universe-projects/construction-site-safety) trên Roboflow Universe.
- **Lấy ảnh từ camera của board:** `tools/capture_frames.sh`, rồi `tools/prep_label_set.py` để gán nhãn sẵn (cần duyệt lại bằng tay).
- **Bắt buộc dùng toolkit và runtime 2.3.2.** Bản 1.6.0 đi kèm firmware biên dịch sai khối attention của YOLO26 trên NPU thật, dù simulator vẫn cho kết quả đúng.
- **Đầu vào phải là 512×288** để dùng được đường RGA. Cỡ có pad như 640×384 vẫn chạy nhưng đổi màu bằng CPU.

Trọng số kèm theo được huấn luyện nhiều bước (CSS trước, rồi tinh chỉnh với 741 ảnh tự chụp), nên chạy lại các lệnh trên sẽ không ra đúng từng con số. Ảnh tự chụp không được công bố vì có mặt người.

## Cấu trúc

```
setup.sh       tải thành phần bên thứ ba vào third_party/
ppe_app/       ứng dụng C++ trên board, dashboard (www/), model, kiểm thử, script triển khai
models/        model ONNX FP32 512×288, để chuyển sang nền tảng khác
training/      chuẩn bị dữ liệu, huấn luyện, xuất ONNX, lượng tử hóa, đo mAP
server/        server nhận và duyệt ảnh bằng chứng
sound/         tạo câu cảnh báo tiếng Việt cho DFPlayer
tools/         chụp ảnh từ camera, gán nhãn sẵn, mở các trang web
docs/          đấu dây, kết quả đo
```

## Lưu ý khi sử dụng

- Đây là sản phẩm thử nghiệm, **không thay thế người giám sát an toàn**. Model có thể bỏ sót và báo nhầm.
- Ảnh người nhận diện được là dữ liệu cá nhân. Hãy thông báo cho người bị ghi hình, giới hạn người được xem, và để người quản lý xác nhận trước khi xử lý vi phạm.

## Giấy phép

Copyright (C) 2026 Trịnh Trần Quốc Bảo, Lê Minh Tân.

Mã nguồn và model phát hành theo [GNU AGPL-3.0](LICENSE), kèm quyền bổ sung cho phép liên kết với thư viện của Rockchip và Luckfox. Bạn được dùng, sửa, phân phối lại, kể cả thương mại, với điều kiện công bố mã nguồn của sản phẩm dùng nó theo cùng giấy phép. Model huấn luyện bằng Ultralytics YOLO26 nên muốn dùng trong sản phẩm đóng thì cần thêm giấy phép Enterprise của Ultralytics.

Chi tiết và danh sách thành phần bên thứ ba: [THIRD_PARTY.md](THIRD_PARTY.md).

Dự án đạt giải Nhì cuộc thi Edge AI Design Challenge 2026, Khoa Điện – Điện tử, Trường Đại học Công nghệ Kỹ thuật TP. Hồ Chí Minh.
