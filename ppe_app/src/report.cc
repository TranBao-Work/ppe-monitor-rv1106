#include "report.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <chrono>

#include "common.h"

void Reporter::start(Camera *cam, const std::string &host, int port, const std::string &device) {
    cam_ = cam;
    host_ = host;
    port_ = port;
    device_ = device;
    th_ = std::thread(&Reporter::loop, this);
    printf("[report] gửi bằng chứng về http://%s:%d, thiết bị %s\n", host.c_str(), port, device.c_str());
}

void Reporter::stop() {
    if (!th_.joinable()) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    th_.join();
}

void Reporter::submit(const EvidenceJob &job) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        todo_.push_back(job);
        st_.captured++;
    }
    cv_.notify_one();
}

Reporter::Stats Reporter::stats() {
    std::lock_guard<std::mutex> lk(mu_);
    Stats s = st_;
    s.queued = (int)(queue_.size() + todo_.size());
    return s;
}

// Kết nối có giới hạn thời gian: server tắt hoặc rút dây mạng không được làm luồng này treo lâu
static int connect_timeout(const char *host, int port, int ms) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    int r = connect(fd, (sockaddr *)&a, sizeof(a));
    if (r < 0) {
        pollfd p = {fd, POLLOUT, 0};
        int err = -1;
        socklen_t len = sizeof(err);
        if (poll(&p, 1, ms) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    timeval tv = {3, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return fd;
}

static bool send_all(int fd, const void *data, size_t len) {
    const char *p = (const char *)data;
    while (len > 0) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n <= 0) return false;
        p += n;
        len -= n;
    }
    return true;
}

bool Reporter::post(const Item &it) {
    int fd = connect_timeout(host_.c_str(), port_, 1500);
    if (fd < 0) return false;
    const EvidenceJob &j = it.job;
    // Đồng hồ board không có pin RTC nên không tin được: gửi tuổi sự kiện, server tự tính giờ từ lúc nhận
    char head[512];
    int n = snprintf(head, sizeof(head),
                     "POST /api/evidence HTTP/1.0\r\nHost: %s\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n"
                     "X-PPE-Device: %s\r\nX-PPE-Track: %d\r\nX-PPE-No-Helmet: %d\r\nX-PPE-No-Vest: %d\r\n"
                     "X-PPE-Score: %.2f\r\nX-PPE-Age: %.1f\r\n\r\n",
                     host_.c_str(), it.jpeg.size(), device_.c_str(), j.id, j.no_helmet, j.no_vest, j.score,
                     (now_ms() - j.t_ms) / 1000);
    bool ok = send_all(fd, head, n) && send_all(fd, it.jpeg.data(), it.jpeg.size());
    if (ok) {
        char resp[32] = {};
        ok = recv(fd, resp, sizeof(resp) - 1, 0) > 12 && !strncmp(resp + 9, "200", 3);
    }
    close(fd);
    return ok;
}

void Reporter::loop() {
    setpriority(PRIO_PROCESS, syscall(SYS_gettid), 10);  // sau luồng AI và luồng hiển thị
    while (true) {
        EvidenceJob job;
        bool have_job = false, have_item = false;
        Item item;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_ || !todo_.empty() || !queue_.empty(); });
            if (stop_) break;
            if (!todo_.empty()) {
                job = todo_.front();
                todo_.pop_front();
                have_job = true;
            } else {
                item = queue_.front();  // giữ trong hàng đợi tới khi server xác nhận
                have_item = true;
            }
        }
        if (have_job) {
            Item it;
            it.job = job;
            bool ok = cam_->ev_encode(job.buf, it.jpeg);
            cam_->ev_free(job.buf);
            std::lock_guard<std::mutex> lk(mu_);
            if (!ok) { st_.dropped++; continue; }
            st_.last_kb = it.jpeg.size() / 1024.0;
            if (queue_.size() >= MAX_QUEUE) { queue_.pop_front(); st_.dropped++; }
            queue_.push_back(std::move(it));
            continue;
        }
        if (!have_item) continue;
        bool ok = post(item);
        std::unique_lock<std::mutex> lk(mu_);
        st_.online = ok;
        if (ok) {
            // ảnh cũ có thể đã bị đẩy khỏi hàng đợi trong lúc gửi; chỉ bỏ nếu vẫn là nó
            if (!queue_.empty() && queue_.front().job.t_ms == item.job.t_ms && queue_.front().job.id == item.job.id)
                queue_.pop_front();
            st_.sent++;
            printf("[report] đã gửi người #%d (%.1f KB)\n", item.job.id, item.jpeg.size() / 1024.0);
        } else {
            // Server không phản hồi: 3 s sau thử lại, nếu có ảnh mới thì đi nén trước
            cv_.wait_for(lk, std::chrono::seconds(3), [&] { return stop_ || !todo_.empty(); });
        }
    }
}
