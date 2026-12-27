#include "alarm.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

static bool write_file(const char *path, const char *s) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return false;
    bool ok = write(fd, s, strlen(s)) == (ssize_t)strlen(s);
    close(fd);
    return ok;
}

// direction "high"/"low" đặt output và mức ban đầu cùng lúc
static int gpio_open(int n, const char *direction) {
    char path[64], num[8];
    snprintf(num, sizeof(num), "%d", n);
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", n);
    if (access(path, F_OK) != 0) write_file("/sys/class/gpio/export", num);
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/direction", n);
    if (!write_file(path, direction)) { printf("[gpio] không đặt được hướng GPIO %d\n", n); return -1; }
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", n);
    return open(path, strcmp(direction, "in") == 0 ? O_RDONLY : O_WRONLY);
}

static void gpio_set(int fd, int v) {
    if (fd >= 0) pwrite(fd, v ? "1" : "0", 1, 0);
}

bool Alarm::init(bool enabled) {
    enabled_ = enabled;
    if (!enabled_) { printf("[gpio] tắt (chạy với --gpio để bật LED/nút)\n"); return true; }
    fd_red_ = gpio_open(GPIO_LED_RED, "low");
    fd_green_ = gpio_open(GPIO_LED_GREEN, "low");
    fd_button_ = gpio_open(GPIO_BUTTON, "in");
    if (fd_red_ < 0 || fd_green_ < 0 || fd_button_ < 0) { release(); return false; }

    // tự kiểm tra: hai LED sáng ngắn
    gpio_set(fd_red_, 1);
    gpio_set(fd_green_, 1);
    usleep(500 * 1000);
    gpio_set(fd_red_, 0);
    button_thread_ = std::thread(&Alarm::button_loop, this);
    printf("[gpio] LED đỏ %d, LED xanh %d, nút %d\n", GPIO_LED_RED, GPIO_LED_GREEN, GPIO_BUTTON);
    return true;
}

void Alarm::button_loop() {
    int prev = 0;
    while (!stop_) {
        char c = '0';
        pread(fd_button_, &c, 1, 0);
        int v = c == '1';
        if (v && !prev) {  // cạnh lên; lấy mẫu 20 ms nên dội phím không ảnh hưởng nhiều
            mute_until_ = now_ms() + mute_ms;
            printf("[gpio] nút nhấn: tắt loa %.0f s\n", mute_ms / 1000);
        }
        prev = v;
        usleep(20 * 1000);
    }
}

void Alarm::update(bool alarm) {
    if (!enabled_) return;
    gpio_set(fd_red_, alarm);
    gpio_set(fd_green_, !alarm);
}

void Alarm::release() {
    stop_ = true;
    if (button_thread_.joinable()) button_thread_.join();
    gpio_set(fd_red_, 0);
    gpio_set(fd_green_, 0);
    for (int *fd : {&fd_red_, &fd_green_, &fd_button_})
        if (*fd >= 0) { close(*fd); *fd = -1; }
}
