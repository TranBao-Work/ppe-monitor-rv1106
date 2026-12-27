// Gửi ảnh bằng chứng về server nội bộ: luồng riêng, độ ưu tiên thấp, nén JPEG bằng VENC.
// Mất mạng thì giữ trong hàng đợi trên RAM (tối đa MAX_QUEUE ảnh, mất khi tắt nguồn), có mạng gửi tiếp.
// LED, loa không phụ thuộc vào phần này.
#pragma once
#include <stdint.h>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "camera.h"

struct EvidenceJob {
    int buf;                 // khung đã cắt trong Camera (ev_capture)
    int id;
    bool no_helmet, no_vest;
    float score;
    double t_ms;
};

class Reporter {
public:
    void start(Camera *cam, const std::string &host, int port, const std::string &device);
    void stop();
    bool enabled() const { return cam_ != nullptr; }
    void submit(const EvidenceJob &job);

    struct Stats {
        long captured = 0, sent = 0, dropped = 0;
        int queued = 0;
        bool online = false;
        double last_kb = 0;
    };
    Stats stats();

private:
    struct Item {
        EvidenceJob job;
        std::vector<uint8_t> jpeg;
    };
    static const size_t MAX_QUEUE = 30;
    void loop();
    bool post(const Item &it);

    Camera *cam_ = nullptr;
    std::string host_, device_;
    int port_ = 5000;
    bool stop_ = false;
    std::thread th_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<EvidenceJob> todo_;  // chờ nén
    std::deque<Item> queue_;        // chờ gửi
    Stats st_;
};
