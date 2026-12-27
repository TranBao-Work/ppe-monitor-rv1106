# Kết quả đo

Đo trên Luckfox Pico Max (RV1106G3), camera SC3336, tháng 10–11/2026. Trừ khi ghi khác, số liệu là của cấu hình trong repo: đầu vào 512×288, INT8, có kênh 1080p.

## Hiệu năng hệ thống

Cảnh trống, `--idle-fps 0` để luôn chạy toàn tốc độ, không có người xem video.

| Chỉ số | Giá trị |
|---|---|
| FPS phát hiện / video | 30.0 / 30.0 (giới hạn camera) |
| NPU mỗi khung | 31.7 ms |
| Luồng AI giữ một khung | 33.1 ms (chu kỳ camera 33.3 ms, biên rất mỏng) |
| Tải NPU / CPU của ứng dụng | 91% / 13.5% |
| RAM ứng dụng (RSS) | 13.0 MB |
| Bộ nhớ DMA của model / file model | 5.11 MB / 3.83 MB |
| Công suất cả board: nghỉ / chờ / giám sát | 0.141 / 0.372 / 0.578 W |
| Năng lượng mỗi khung hình | 19.3 mJ |
| Nhiệt độ SoC cao nhất, 30 phút | 66.0 °C (trong vỏ, ngoài trời 27 °C, bóng râm, tản nhôm 9×9×5 mm, không quạt) |

Công suất đo ở cổng USB-C bằng đồng hồ KWS-1902C, trung bình 60 giây.

## Độ chính xác

mAP50 / mAP50-95, cùng một hàm đánh giá ([training/ppe_eval.py](../training/ppe_eval.py)).

| Tập test | Ảnh | FP32 | INT8, NPU thật |
|---|---|---|---|
| CSS, công khai | 82 | 0.614 / 0.366 | **0.615 / 0.372** |
| Hành lang, SC3336 | 44 | 0.965 / 0.793 | 0.966 / 0.794 |
| Trong phòng, SC3336 (chỉ có `person`, `no_helmet`) | 29 | 0.995 / 0.810 | 0.994 / 0.805 |
| Điện thoại | 60 | 0.992 / 0.850 | 0.992 / 0.855 |

**Chỉ tập CSS phản ánh khả năng tổng quát.** Ba tập còn lại cùng người, cùng nơi quay với dữ liệu huấn luyện, chỉ khác khung hình.

Precision / recall ở điểm làm việc (ngưỡng 0.35, đã loại box trùng), trên NPU:

| Lớp | CSS | Hành lang | Điện thoại |
|---|---|---|---|
| `person` | 0.96 / 0.51 | 1.00 / 0.87 | 1.00 / 1.00 |
| `helmet` | 0.96 / 0.44 | 1.00 / 0.92 | 1.00 / 1.00 |
| `no_helmet` | 0.70 / 0.34 | 0.97 / 0.70 | 1.00 / 0.92 |
| `vest` | 0.86 / 0.49 | 1.00 / 0.87 | 1.00 / 1.00 |

## Hiệu quả từng bước tối ưu

Mỗi cặp đo trên cùng khung cảnh. Các bước này đo trước khi thêm kênh 1080p, riêng công suất đo trên hệ thống hiện tại. Hai dòng đầu so sánh model, ba dòng sau đổi bằng tham số của cùng một file chạy nên bạn đo lại được.

| Bước | Chỉ số | Trước | Sau | Cách tắt để so sánh |
|---|---|---|---|---|
| Lượng tử hóa INT8 | File model | 9.69 MB | 3.83 MB | |
| Đầu vào 640×384 → 512×288 | NPU | 53.3 ms | 28.9 ms | |
| RGA, zero-copy thay OpenCV | Tiền xử lý | 5.30 ms | 1.12 ms | `--cpu-preprocess` |
| | CPU hệ thống | 28% | 11% | |
| Tách luồng vẽ, mã hóa khỏi luồng AI | FPS, cảnh 20 box | 22.6 | 30.0 | `--serial` (thêm `--stress-boxes 20`) |
| Chế độ chờ khi vắng người | Tải NPU, cảnh trống | 81% | 12% | `--idle-fps 0` |
| | Công suất | 0.578 W | 0.372 W | |

## Hạn chế đã biết

- Đầu không đội mũ ở xa (hơn khoảng 4 m) dễ bị bỏ sót.
- Cảnh trống đôi khi vẫn có cảnh báo giả, do box `person` lớn sát mép khung.
- Vạch ảo đã chạy với người thật nhưng **chưa có tỉ lệ đúng, sót** đo được. Logic mới được kiểm thử bằng box giả lập.
- Dữ liệu chưa có điều kiện công trường khắc nghiệt: thiếu sáng, bụi, nắng gắt.
- Ảnh chờ gửi nằm trên RAM, mất khi tắt nguồn.
