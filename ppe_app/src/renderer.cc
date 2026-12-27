#include "renderer.h"

#include <stdio.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "overlay.h"

void Renderer::start(Camera *cam, HttpServer *http, bool threaded) {
    cam_ = cam;
    http_ = http;
    threaded_ = threaded;
    if (threaded_) th_ = std::thread(&Renderer::loop, this);
    printf("[render] vẽ + mã hóa: %s\n", threaded_ ? "luồng riêng, song song với NPU" : "nối tiếp trong luồng AI");
}

void Renderer::stop() {
    if (!th_.joinable()) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    th_.join();
}

int Renderer::acquire() {
    if (!threaded_) return 0;
    std::lock_guard<std::mutex> lk(mu_);
    // 3 khung: một khung luồng hiển thị đang dùng, một khung chờ trong hộp thư -> luôn còn ít nhất một khung trống
    for (int i = 0; i < Camera::NUM_DISP; i++)
        if (i != showing_ && !(has_pending_ && pending_.buf == i)) return i;
    return 0;  // không xảy ra
}

void Renderer::submit(RenderJob &job) {
    if (!threaded_) {
        render(job);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (has_pending_) st_.dropped++;
        std::swap(pending_, job);
        has_pending_ = true;
    }
    cv_.notify_one();
}

Renderer::Stats Renderer::stats() {
    std::lock_guard<std::mutex> lk(mu_);
    return st_;
}

void Renderer::loop() {
    // Nhường luồng AI khi CPU bận (nice +5 cho riêng luồng này): khung video có thể rớt, phát hiện thì không trễ
    setpriority(PRIO_PROCESS, syscall(SYS_gettid), 5);
    RenderJob job;
    while (true) {
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_ || has_pending_; });
            if (stop_) break;
            std::swap(job, pending_);
            has_pending_ = false;
            showing_ = job.buf;
        }
        render(job);
        std::lock_guard<std::mutex> lk(mu_);
        showing_ = -1;
    }
}

void Renderer::render(const RenderJob &j) {
    double t0 = now_ms();
    cv::Mat &img = cam_->display(j.buf);
    if (j.line_on) draw_line(img, j.line, j.line_flip, j.crossed);
    draw_detections(img, j.dets, j.v);
    draw_status(img, j.alarm, j.v, j.fps, j.npu_ms, j.idle);
    double t1 = now_ms();
    bool want_jpeg = http_->mjpeg_clients() > 0;  // không ai xem thì khỏi mã hóa JPEG (tiết kiệm điện)
    cam_->encode(j.buf, want_jpeg ? &jpeg_ : nullptr);
    if (want_jpeg && !jpeg_.empty()) http_->push_jpeg(jpeg_);
    double t2 = now_ms();

    std::lock_guard<std::mutex> lk(mu_);
    auto ema = [](double &a, double v) { a = a == 0 ? v : 0.9 * a + 0.1 * v; };
    ema(st_.draw_ms, t1 - t0);
    ema(st_.enc_ms, t2 - t1);
    if (t_last_ > 0) {
        float inst = 1000.0f / (float)(t2 - t_last_);
        st_.video_fps = st_.video_fps == 0 ? inst : 0.9f * st_.video_fps + 0.1f * inst;
    }
    t_last_ = t2;
    st_.shown++;
}
