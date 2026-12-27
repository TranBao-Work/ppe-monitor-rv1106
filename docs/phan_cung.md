# Đấu dây LED, nút nhấn, loa

Toàn bộ dây nằm ở **cạnh phải** của Luckfox Pico Max (pin 21–40). Nhìn từ trên, cổng USB-C hướng lên, pin 40 ở trên cùng. Sơ đồ chân chính thức: [wiki Luckfox](https://wiki.luckfox.com/Luckfox-Pico-Pro-Max/).

![Sơ đồ đấu dây LED, nút nhấn, DFPlayer và loa](images/so_do_day.svg)

| Chức năng | Pin | Tên chân | GPIO | Cách nối |
|---|---|---|---|---|
| LED đỏ, đang có vi phạm | 25 | GPIO2_A1 | 65 | Pin 25 → 330 Ω → LED (+), LED (−) → GND |
| LED xanh, không vi phạm | 24 | GPIO2_A0 | 64 | Pin 24 → 330 Ω → LED (+), LED (−) → GND |
| Nút tắt loa 30 giây | 26 | GPIO2_A2 | 66 | 3V3 → nút → điểm N; N → 10 kΩ → GND; N → 1 kΩ → Pin 26 |
| Nguồn cho nút | 36 | 3V3 | | |
| GND chung | 28 | GND | | |
| DFPlayer VCC | 40 | VBUS (5 V) | | Thêm tụ 470 µF và 100 nF sát chân VCC–GND của module |
| DFPlayer GND | 38 | GND | | |
| DFPlayer RX | 21 | UART1_TX | | Pin 21 → 1 kΩ → RX |
| Loa 8 Ω, 1–3 W | | | | Nối thẳng vào SPK_1, SPK_2 của DFPlayer, không nối xuống GND |

## Không được chạm

| Pin | Vì sao |
|---|---|
| 37 (3V3_EN) | Chạm GND là sập nguồn. Nằm ngay cạnh Pin 36 |
| 39 (VSYS) | Để trống |
| 30 (RESET) | Chạm GND là board khởi động lại |
| 31, 32 (ADC) | Miền 1.8 V, không nối 3.3 V |

- **Rút nguồn trước khi cắm hoặc rút dây.** GPIO chỉ chịu 3.3 V. Pin 40 (5 V) chỉ nối tới VCC của DFPlayer.
- Trước khi cấp điện, đo thông mạch: các chân kề nhau 23–24, 24–25, 25–26, 36–37 và 3V3–GND đều không được thông.
- Dùng nguồn USB-C từ 2 A và cáp ngắn. Khi loa đọc, dòng đỉnh đo được 0.45 A; nguồn yếu có thể làm board khởi động lại.

## Thử LED và nút

Trong `adb shell`, lúc ứng dụng chưa bật `--gpio`:

```sh
echo 65 > /sys/class/gpio/export
echo out > /sys/class/gpio/gpio65/direction
echo 1 > /sys/class/gpio/gpio65/value      # LED đỏ sáng, ghi 0 để tắt. LED xanh: đổi 65 thành 64

echo 66 > /sys/class/gpio/export; echo in > /sys/class/gpio/gpio66/direction
cat /sys/class/gpio/gpio66/value           # 1 khi đang nhấn
```

## Bật giọng nói

1. **Tạo file âm thanh:** `pip install edge-tts`, cài `ffmpeg`, chạy `sound/make_sounds.sh`. Kết quả ở `sound/mp3/`. Có thể thay bằng file tự thu, giữ đúng tên:

   | File | Nội dung |
   |---|---|
   | `0001.mp3` | Thiếu mũ |
   | `0002.mp3` | Thiếu áo |
   | `0003.mp3` | Thiếu cả hai |
   | `0004.mp3` | Hệ thống sẵn sàng, phát lúc khởi động |

2. **Chép vào thẻ nhớ:** thẻ microSD tối đa 32 GB, định dạng FAT32, chép cả thư mục `mp3/` vào gốc thẻ.
3. **Bật UART1 trên board:** firmware mặc định tắt. Đặt `UART1_M1_STATUS=1` trong `/etc/luckfox.cfg` (sửa dòng có sẵn hoặc thêm mới) rồi khởi động lại, phải thấy `/dev/ttyS1`.
4. **Thử:**

   ```sh
   stty -F /dev/ttyS1 9600 raw -echo
   printf "\176\377\006\022\000\000\004\376\345\357" > /dev/ttyS1    # phát 0004.mp3
   ```

5. Thêm `--voice` vào tham số của ứng dụng.

Muốn thử riêng module: cấp nguồn, cắm loa và thẻ, chạm chân IO_2 xuống GND trong chốc lát, module sẽ phát một bài.
