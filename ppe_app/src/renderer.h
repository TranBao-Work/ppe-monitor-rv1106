// Luồng hiển thị: vẽ box + mã hóa (H.264 RTSP, JPEG dashboard), tách khỏi luồng AI.
// RV1106 chỉ có 1 nhân CPU: hai luồng không chạy song song trên CPU, nhưng trong 30 ms NPU chạy thì luồng AI
// chỉ đứng đợi -> luồng hiển thị dùng khoảng CPU rảnh đó. Vẽ/mã hóa không còn nằm trên đường camera -> NPU -> cảnh báo.
//
// Trao khung qua "hộp thư" 1 chỗ: luồng AI không bao giờ chờ luồng hiển thị. Hiển thị chưa kịp lấy khung cũ thì
// khung cũ bị thay bằng khung mới (video rớt khung, phát hiện và cảnh báo không chậm theo).
#pragma once
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include "camera.h"
#include "common.h"
#include "http.h"
#include "rules.h"

struct RenderJob {
    int buf = 0;              // khung hiển thị (Camera::display) đang chứa ảnh mà AI đã nhìn
    std::vector<Det> dets;
    Verdict v;
    bool alarm = false, idle = false;
    float fps = 0;
    double npu_ms = 0;
    bool line_on = false, line_flip = false, crossed = false;  // crossed: vừa có người phớt lờ cảnh báo qua vạch
    int line[4] = {};
};

class Renderer {
public:
    // threaded = false: vẽ + mã hóa ngay trong luồng gọi submit() (cách cũ, để so sánh: --serial)
    void start(Camera *cam, HttpServer *http, bool threaded);
    void stop();
    bool threaded() const { return threaded_; }

    int acquire();                  // luồng AI: chọn khung hiển thị trống để RGA chép khung camera mới vào
    void submit(RenderJob &job);    // luồng AI: giao khung đã có kết quả cho luồng hiển thị

    struct Stats {
        double draw_ms = 0, enc_ms = 0;  // EMA thời gian vẽ / mã hóa một khung
        float video_fps = 0;             // số khung thực sự được vẽ + mã hóa mỗi giây
        long shown = 0, dropped = 0;     // dropped: khung bị khung mới hơn thay trước khi kịp vẽ
    };
    Stats stats();

private:
    void loop();
    void render(const RenderJob &j);

    Camera *cam_ = nullptr;
    HttpServer *http_ = nullptr;
    bool threaded_ = false, stop_ = false;
    std::thread th_;
    std::mutex mu_;
    std::condition_variable cv_;
    RenderJob pending_;
    bool has_pending_ = false;
    int showing_ = -1;              // khung luồng hiển thị đang vẽ/mã hóa
    Stats st_;
    double t_last_ = 0;
    std::vector<uint8_t> jpeg_;
};
