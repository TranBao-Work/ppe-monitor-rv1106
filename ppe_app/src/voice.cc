#include "voice.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

static const int CMD_VOLUME = 0x06, CMD_PLAY_MP3_FOLDER = 0x12, CMD_STOP = 0x16;

bool Voice::init(bool enabled, const char *dev) {
    if (!enabled) { printf("[voice] tắt (chạy với --voice để bật loa)\n"); return true; }
    fd_ = open(dev, O_WRONLY | O_NOCTTY);
    if (fd_ < 0) { printf("[voice] không mở được %s (đã bật UART1 trong /etc/luckfox.cfg chưa?)\n", dev); return false; }
    termios tio{};
    tcgetattr(fd_, &tio);
    cfmakeraw(&tio);
    cfsetispeed(&tio, B9600);
    cfsetospeed(&tio, B9600);
    tio.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS);  // 8N1, không kiểm soát luồng (chân RTS/CTS là LED)
    tio.c_cflag |= CS8 | CLOCAL;
    tcsetattr(fd_, TCSANOW, &tio);
    send(CMD_VOLUME, volume);
    usleep(100 * 1000);
    send(CMD_PLAY_MP3_FOLDER, TRACK_READY);  // "Hệ thống giám sát an toàn đã sẵn sàng" = tự kiểm tra loa
    printf("[voice] DFPlayer trên %s, âm lượng %d/30\n", dev, volume);
    return true;
}

// Khung lệnh DFPlayer: 7E FF 06 cmd 00(không phản hồi) hi lo checksum_hi checksum_lo EF
void Voice::send(int cmd, int param) {
    if (fd_ < 0) return;
    uint8_t f[10] = {0x7E, 0xFF, 0x06, (uint8_t)cmd, 0x00, (uint8_t)(param >> 8), (uint8_t)param, 0, 0, 0xEF};
    uint16_t sum = 0;
    for (int i = 1; i < 7; i++) sum += f[i];
    sum = (uint16_t)(0 - sum);
    f[7] = sum >> 8;
    f[8] = sum & 0xFF;
    if (write(fd_, f, sizeof(f)) != (ssize_t)sizeof(f)) printf("[voice] gửi lệnh 0x%02X lỗi\n", cmd);
}

void Voice::update(bool alarm, bool no_helmet, bool no_vest, bool muted, double t_ms) {
    if (fd_ < 0) return;
    int track = no_helmet && no_vest ? TRACK_BOTH : no_helmet ? TRACK_NO_HELMET : TRACK_NO_VEST;
    if (alarm && !muted) {
        bool start = !was_alarm_;                                            // sự kiện mới bắt đầu
        bool repeat = t_ms - t_last_ >= repeat_ms;                           // vẫn còn vi phạm: nhắc lại
        bool changed = track != last_track_ && t_ms - t_last_ >= clip_ms;   // thêm loại vi phạm: đọc câu mới
        if ((start && t_ms - t_last_ >= clip_ms) || repeat || changed) {
            send(CMD_PLAY_MP3_FOLDER, track);
            last_track_ = track;
            t_last_ = t_ms;
            plays_++;
            stopped_ = false;
        }
    } else if (muted && !stopped_) {  // nhấn nút: dừng luôn câu đang đọc
        send(CMD_STOP, 0);
        stopped_ = true;
    }
    was_alarm_ = alarm;
}

void Voice::release() {
    if (fd_ < 0) return;
    send(CMD_STOP, 0);
    tcdrain(fd_);
    close(fd_);
    fd_ = -1;
}
