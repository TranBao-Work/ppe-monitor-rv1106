// LED, nút nhấn qua GPIO sysfs. Chân: xem docs/phan_cung.md. Âm thanh cảnh báo do loa DFPlayer đảm nhận (voice.h)
#pragma once
#include <atomic>
#include <thread>

class Alarm {
public:
    static const int GPIO_LED_GREEN = 64, GPIO_LED_RED = 65, GPIO_BUTTON = 66;
    double mute_ms = 30000;  // nhấn nút: tắt loa trong khoảng này

    // enabled = false: chỉ tính trạng thái (hiện trên dashboard), không đụng tới GPIO
    bool init(bool enabled);
    void update(bool alarm);               // gọi mỗi khung
    void release();                        // tắt LED, dừng luồng nút

    bool enabled() const { return enabled_; }
    bool muted(double t_ms) const { return t_ms < mute_until_.load(); }

private:
    bool enabled_ = false;
    int fd_red_ = -1, fd_green_ = -1, fd_button_ = -1;
    std::atomic<double> mute_until_{0};
    std::atomic<bool> stop_{false};
    std::thread button_thread_;
    void button_loop();
};
