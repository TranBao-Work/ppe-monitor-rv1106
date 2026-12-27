// Camera SC3336 -> VI (NV12) ; khung hiển thị RGB -> VENC H.264 (RTSP /live/0) + VENC MJPEG (dashboard)
// Có NUM_DISP khung hiển thị dùng luân phiên: luồng AI ghi khung mới vào một khung trống trong lúc
// luồng hiển thị còn vẽ/mã hóa khung trước (xem renderer.h)
#pragma once
#include <stdint.h>

#include <atomic>
#include <vector>

#include "common.h"
#include "opencv2/core/core.hpp"
#include "rtsp_demo.h"
#include "sample_comm.h"

class Camera {
public:
    static const int NUM_DISP = 3, NUM_EV = 2;
    static const int EV_W = 480, EV_H = 720;  // ảnh bằng chứng: khung dọc 2:3 cố định vì kênh VENC có kích thước cố định
    // out_w x out_h: kích thước khung hiển thị (= input model). Camera cho khung 16:9 cùng chiều rộng, đặt giữa theo chiều dọc
    // hi_w x hi_h > 0: mở thêm kênh VI 1 cùng camera, độ phân giải cao, để cắt ảnh bằng chứng
    bool init(int out_w, int out_h, bool rtsp, int jpeg_quality, int hi_w = 0, int hi_h = 0);
    void release();

    // Đường CPU: lấy một khung camera, OpenCV đổi NV12 -> RGB ghi vào vùng dst (rows x cols = cam_h x cam_w)
    bool grab(cv::Mat &dst, int timeout_ms);
    // Đường RGA (phần cứng): NV12 -> RGB ghi thẳng vào input NPU (fd), rồi RGA chép sang khung hiển thị.
    // CPU không chạm vào pixel. check != nullptr: chụp thêm bản OpenCV của cùng khung để so sánh.
    bool use_rga(int npu_fd, int npu_size, int npu_wstride);  // input NPU (bộ nhớ không cache) làm đích RGA
    bool grab_rga(int timeout_ms, int disp, cv::Mat *check = nullptr);  // disp: khung hiển thị nhận bản chép
    // Chế độ chờ: lấy một khung rồi trả lại ngay, không đổi màu (camera vẫn chạy 30 FPS, bỏ khung chỉ ở phía app)
    bool skip(int timeout_ms);
    // Giữ khung độ phân giải cao mới nhất (không chép, không chờ), trả lại khung giữ trước đó.
    // Hai kênh lệch nhau tối đa vài khung, xem hi_lag_ms: khi cắt ảnh phải chừa lề.
    bool grab_hires();
    bool has_hires() const { return hi_w_ > 0; }
    // Cắt người trong box (tọa độ khung model) từ khung cao đang giữ bằng RGA, có chừa lề. Trả về số khung hoặc -1.
    int ev_capture(const Det &box);
    bool ev_encode(int i, std::vector<uint8_t> &jpeg);  // nén JPEG phần cứng; chỉ luồng gửi gọi
    void ev_free(int i) { ev_[i].busy = false; }
    double ev_crop_ms = 0;  // thời gian cắt lần gần nhất
    double hi_lag_ms = 0;  // độ lệch thời gian trung bình giữa khung cao và khung vừa xử lý
    double cvt_ms = 0;  // thời gian đổi màu (+ chép, với RGA) của lần grab gần nhất
    int cam_w() const { return cam_w_; }
    int cam_h() const { return cam_h_; }
    int pad_top() const { return (out_h_ - cam_h_) / 2; }

    cv::Mat &display(int i) { return disp_[i].mat; }  // khung RGB để vẽ, nằm trong bộ nhớ DMA mà VENC đọc trực tiếp
    // Mã hóa khung hiển thị i: luôn ra H.264 (nếu bật RTSP); jpeg != nullptr thì ra thêm một ảnh JPEG.
    // Chỉ một luồng được gọi (luồng hiển thị).
    void encode(int i, std::vector<uint8_t> *jpeg);

private:
    int out_w_ = 0, out_h_ = 0, cam_w_ = 0, cam_h_ = 0;
    bool rtsp_on_ = false, inited_ = false;
    int npu_handle_ = 0, npu_wstride_ = 0;  // rga_buffer_handle_t
    rtsp_demo_handle rtsp_ = nullptr;
    rtsp_session_handle sess_ = nullptr;
    MB_POOL pool_ = MB_INVALID_POOLID;
    struct Disp {
        MB_BLK blk = MB_INVALID_HANDLE;
        cv::Mat mat;
        int rga = 0;  // rga_buffer_handle_t
        VIDEO_FRAME_INFO_S frame{};
    } disp_[NUM_DISP];
    VENC_STREAM_S stream_{};
    struct Ev {
        MB_BLK blk = MB_INVALID_HANDLE;
        int rga = 0;
        std::atomic<bool> busy{false};
        VIDEO_FRAME_INFO_S frame{};
    } ev_[NUM_EV];
    MB_POOL ev_pool_ = MB_INVALID_POOLID;
    VENC_STREAM_S ev_stream_{};
    bool ev_init();
    int hi_w_ = 0, hi_h_ = 0;
    bool hi_held_ = false;
    VIDEO_FRAME_INFO_S hi_{};
    uint64_t last_pts_ = 0;  // PTS khung kênh 0 gần nhất
};
