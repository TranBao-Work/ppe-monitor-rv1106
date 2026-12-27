// Giọng nói cảnh báo qua module DFPlayer Mini: UART1 (/dev/ttyS1, Pin 21 TX), 9600 8N1, chỉ gửi lệnh.
// Thẻ nhớ: /mp3/0001.mp3 thiếu mũ, 0002 thiếu áo, 0003 thiếu cả hai, 0004 "hệ thống sẵn sàng" (xem docs/phan_cung.md)
#pragma once

class Voice {
public:
    enum Track { TRACK_NO_HELMET = 1, TRACK_NO_VEST = 2, TRACK_BOTH = 3, TRACK_READY = 4 };
    int volume = 20;           // 0–30
    double repeat_ms = 8000;   // vi phạm còn kéo dài thì nhắc lại sau khoảng này
    double clip_ms = 4000;     // không chen câu mới khi câu trước chưa đọc xong (file dài nhất khoảng 3.8 s)

    // enabled = false: không mở UART (còn ghi nhận trạng thái cho dashboard)
    bool init(bool enabled, const char *dev);
    // Gọi mỗi khung sau Rules::update: alarm = cảnh báo đang bật; no_helmet/no_vest = loại vi phạm của sự kiện
    void update(bool alarm, bool no_helmet, bool no_vest, bool muted, double t_ms);
    void release();

    bool enabled() const { return fd_ >= 0; }
    int last_track() const { return last_track_; }
    int plays() const { return plays_; }

private:
    int fd_ = -1;
    int last_track_ = 0, plays_ = 0;
    double t_last_ = -1e9;
    bool was_alarm_ = false, stopped_ = true;
    void send(int cmd, int param);
};
