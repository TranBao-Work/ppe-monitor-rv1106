// Máy chủ HTTP tối giản (chỉ GET): dashboard tĩnh, /api/stats (JSON), /stream.mjpg, /snapshot.jpg
#pragma once
#include <stdint.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class HttpServer {
public:
    bool start(int port, const std::string &www_dir);
    void stop();

    void set_stats(const std::string &json);              // luồng chính gọi khoảng 4 lần/giây
    void push_jpeg(const std::vector<uint8_t> &jpeg);      // khung JPEG mới cho các client MJPEG
    int mjpeg_clients() const { return mjpeg_clients_; }   // = 0 thì luồng chính khỏi mã hóa JPEG

private:
    int listen_fd_ = -1;
    std::string www_;
    std::atomic<bool> stop_{false};
    std::atomic<int> mjpeg_clients_{0}, active_conns_{0};
    std::thread accept_thread_;

    std::mutex mu_;
    std::condition_variable cv_;
    std::string stats_json_ = "{}";
    std::vector<uint8_t> jpeg_;
    uint64_t jpeg_seq_ = 0;

    void accept_loop();
    void handle(int fd);
    void serve_mjpeg(int fd);
    void serve_file(int fd, const std::string &path);
};
