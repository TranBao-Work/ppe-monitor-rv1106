#include "camera.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "common.h"
#include "im2d.h"
#include "luckfox_mpi.h"
#include "opencv2/imgproc/imgproc.hpp"
#include "rga.h"

static const int VENC_H264 = 0, VENC_JPEG = 1, VENC_EV = 2;

// venc_init() của Luckfox không đặt frame rate/chất lượng cho MJPEG, nên tự tạo kênh JPEG với Qfactor cố định
static bool mjpeg_init(int chn, int w, int h, int quality, PIXEL_FORMAT_E fmt = RK_FMT_RGB888) {
    VENC_CHN_ATTR_S attr;
    memset(&attr, 0, sizeof(attr));
    attr.stVencAttr.enType = RK_VIDEO_ID_MJPEG;
    attr.stVencAttr.enPixelFormat = fmt;
    attr.stVencAttr.u32PicWidth = attr.stVencAttr.u32VirWidth = w;
    attr.stVencAttr.u32PicHeight = attr.stVencAttr.u32VirHeight = h;
    attr.stVencAttr.u32StreamBufCnt = 2;
    attr.stVencAttr.u32BufSize = w * h * 3 / 2;
    attr.stRcAttr.enRcMode = VENC_RC_MODE_MJPEGFIXQP;
    attr.stRcAttr.stMjpegFixQp.u32SrcFrameRateNum = attr.stRcAttr.stMjpegFixQp.fr32DstFrameRateNum = 30;
    attr.stRcAttr.stMjpegFixQp.u32SrcFrameRateDen = attr.stRcAttr.stMjpegFixQp.fr32DstFrameRateDen = 1;
    attr.stRcAttr.stMjpegFixQp.u32Qfactor = quality;
    if (RK_MPI_VENC_CreateChn(chn, &attr) != RK_SUCCESS) return false;
    VENC_RECV_PIC_PARAM_S recv;
    memset(&recv, 0, sizeof(recv));
    recv.s32RecvPicNum = -1;
    return RK_MPI_VENC_StartRecvFrame(chn, &recv) == RK_SUCCESS;
}

bool Camera::init(int out_w, int out_h, bool rtsp, int jpeg_quality, int hi_w, int hi_h) {
    out_w_ = out_w;
    out_h_ = out_h;
    cam_w_ = out_w;
    cam_h_ = even(out_w * 9 / 16);
    rtsp_on_ = rtsp;

    if (SAMPLE_COMM_ISP_Init(0, RK_AIQ_WORKING_MODE_NORMAL, RK_FALSE, "/etc/iqfiles") != RK_SUCCESS ||
        SAMPLE_COMM_ISP_Run(0) != RK_SUCCESS) {
        printf("[cam] ISP lỗi\n");
        return false;
    }
    RK_MPI_SYS_Init();
    inited_ = true;
    if (rtsp_on_) {
        rtsp_ = create_rtsp_demo(554);
        sess_ = rtsp_new_session(rtsp_, "/live/0");
        rtsp_set_video(sess_, RTSP_CODEC_ID_VIDEO_H264, NULL, 0);
        rtsp_sync_video_ts(sess_, rtsp_get_reltime(), rtsp_get_ntptime());
    }
    if (vi_dev_init() != 0 || vi_chn_init(0, cam_w_, cam_h_) != 0) { printf("[cam] VI lỗi\n"); return false; }
    if (hi_w > 0) {
        // 3 buffer: một khung giữ trong lúc NPU chạy, một chờ lấy, một cho ISP ghi.
        // depth tính cả khung đang giữ: depth 1 thì giữ một khung là VI ngừng đưa khung mới
        if (vi_chn_init(1, hi_w, hi_h, 3, 2) != 0) { printf("[cam] kênh cao %dx%d lỗi\n", hi_w, hi_h); return false; }
        hi_w_ = hi_w;
        hi_h_ = hi_h;
        printf("[cam] kênh cao VI 1: %dx%d\n", hi_w, hi_h);
    }
    if (rtsp_on_) venc_init(VENC_H264, out_w_, out_h_, RK_VIDEO_ID_AVC);
    if (!mjpeg_init(VENC_JPEG, out_w_, out_h_, jpeg_quality)) { printf("[cam] VENC MJPEG lỗi\n"); return false; }

    MB_POOL_CONFIG_S pc;
    memset(&pc, 0, sizeof(pc));
    pc.u64MBSize = out_w_ * out_h_ * 3;
    pc.u32MBCnt = NUM_DISP;
    pc.enAllocType = MB_ALLOC_TYPE_DMA;
    // Không cache: RGA ghi khung vào đây bằng DMA rồi CPU vẽ lên -> tránh dòng cache cũ ghi đè ảnh mới.
    // CPU chỉ vẽ vài box/nhãn nên bỏ cache không tốn đáng kể.
    pc.enRemapMode = MB_REMAP_MODE_NOCACHE;
    pool_ = RK_MPI_MB_CreatePool(&pc);
    for (Disp &d : disp_) {
        d.blk = RK_MPI_MB_GetMB(pool_, pc.u64MBSize, RK_TRUE);
        if (d.blk == MB_INVALID_HANDLE) { printf("[cam] thiếu bộ nhớ khung hiển thị\n"); return false; }
        d.mat = cv::Mat(out_h_, out_w_, CV_8UC3, RK_MPI_MB_Handle2VirAddr(d.blk));
        d.mat.setTo(cv::Scalar(114, 114, 114));
        VIDEO_FRAME_S &f = d.frame.stVFrame;
        f.u32Width = f.u32VirWidth = out_w_;
        f.u32Height = f.u32VirHeight = out_h_;
        f.enPixelFormat = RK_FMT_RGB888;
        f.u32FrameFlag = 160;
        f.pMbBlk = d.blk;
    }
    stream_.pstPack = new VENC_PACK_S();
    if (hi_w_ > 0 && !ev_init()) return false;
    printf("[cam] camera %dx%d -> khung %dx%d, RTSP %s\n", cam_w_, cam_h_, out_w_, out_h_, rtsp_on_ ? "bật" : "tắt");
    return true;
}

bool Camera::grab(cv::Mat &dst, int timeout_ms) {
    VIDEO_FRAME_INFO_S vi;
    if (RK_MPI_VI_GetChnFrame(0, 0, &vi, timeout_ms) != RK_SUCCESS) return false;
    last_pts_ = vi.stVFrame.u64PTS;
    double t0 = now_ms();
    cv::Mat nv12(cam_h_ * 3 / 2, cam_w_, CV_8UC1, RK_MPI_MB_Handle2VirAddr(vi.stVFrame.pMbBlk));
    cv::cvtColor(nv12, dst, cv::COLOR_YUV2RGB_NV12);
    cvt_ms = now_ms() - t0;
    RK_MPI_VI_ReleaseChnFrame(0, 0, &vi);
    return true;
}

bool Camera::use_rga(int npu_fd, int npu_size, int npu_wstride) {
    if (pad_top() != 0) {  // imcvtcolor ghi cả khung; khung có pad (640x384) giữ đường CPU
        printf("[rga] khung có pad %d hàng, dùng đường CPU\n", pad_top());
        return false;
    }
    npu_wstride_ = npu_wstride;
    npu_handle_ = importbuffer_fd(npu_fd, npu_size);
    bool ok = npu_handle_ != 0;
    for (Disp &d : disp_) ok = ok && (d.rga = importbuffer_fd(RK_MPI_MB_Handle2Fd(d.blk), out_w_ * out_h_ * 3));
    if (!ok) { printf("[rga] import buffer lỗi\n"); return false; }
    printf("[rga] %s: NV12->RGB và chép khung hiển thị chạy trên RGA\n", querystring(RGA_VERSION));
    return true;
}

bool Camera::grab_rga(int timeout_ms, int di, cv::Mat *check) {
    VIDEO_FRAME_INFO_S vi;
    if (RK_MPI_VI_GetChnFrame(0, 0, &vi, timeout_ms) != RK_SUCCESS) return false;
    last_pts_ = vi.stVFrame.u64PTS;
    double t0 = now_ms();
    int src_size = cam_w_ * cam_h_ * 3 / 2;
    rga_buffer_handle_t src_h = importbuffer_fd(RK_MPI_MB_Handle2Fd(vi.stVFrame.pMbBlk), src_size);
    rga_buffer_t src = wrapbuffer_handle(src_h, cam_w_, cam_h_, RK_FORMAT_YCbCr_420_SP);
    rga_buffer_t npu = wrapbuffer_handle(npu_handle_, out_w_, out_h_, RK_FORMAT_RGB_888, npu_wstride_, out_h_);
    rga_buffer_t disp = wrapbuffer_handle(disp_[di].rga, out_w_, out_h_, RK_FORMAT_RGB_888);
    IM_STATUS s1 = imcvtcolor(src, npu, RK_FORMAT_YCbCr_420_SP, RK_FORMAT_RGB_888, IM_YUV_TO_RGB_BT601_LIMIT);
    IM_STATUS s2 = imcopy(npu, disp);
    if (check) {
        cv::Mat nv12(cam_h_ * 3 / 2, cam_w_, CV_8UC1, RK_MPI_MB_Handle2VirAddr(vi.stVFrame.pMbBlk));
        cv::cvtColor(nv12, *check, cv::COLOR_YUV2RGB_NV12);
    }
    releasebuffer_handle(src_h);
    RK_MPI_VI_ReleaseChnFrame(0, 0, &vi);
    cvt_ms = now_ms() - t0;
    if (s1 != IM_STATUS_SUCCESS || s2 != IM_STATUS_SUCCESS) {
        printf("[rga] lỗi: %s / %s\n", imStrError(s1), imStrError(s2));
        return false;
    }
    return true;
}

bool Camera::skip(int timeout_ms) {
    VIDEO_FRAME_INFO_S vi;
    if (RK_MPI_VI_GetChnFrame(0, 0, &vi, timeout_ms) != RK_SUCCESS) return false;
    last_pts_ = vi.stVFrame.u64PTS;
    RK_MPI_VI_ReleaseChnFrame(0, 0, &vi);
    grab_hires();  // kênh cao cũng phải được rút, nếu không hàng đợi của nó toàn khung cũ
    return true;
}

bool Camera::grab_hires() {
    if (hi_w_ <= 0) return false;
    // Không chờ: chờ khung cao trên đường chính làm rớt FPS. Mỗi khung lấy đúng một lần (lần lấy hụt tốn khoảng 1 ms).
    VIDEO_FRAME_INFO_S f;
    if (RK_MPI_VI_GetChnFrame(0, 1, &f, 0) == RK_SUCCESS) {
        if (hi_held_) RK_MPI_VI_ReleaseChnFrame(0, 1, &hi_);
        hi_ = f;
        hi_held_ = true;
    }
    if (!hi_held_) return false;
    double dt = fabs((double)((int64_t)hi_.stVFrame.u64PTS - (int64_t)last_pts_)) / 1000.0;
    hi_lag_ms = hi_lag_ms == 0 ? dt : 0.95 * hi_lag_ms + 0.05 * dt;
    return true;
}

bool Camera::ev_init() {
    if (!mjpeg_init(VENC_EV, EV_W, EV_H, 85, RK_FMT_YUV420SP)) { printf("[cam] VENC bằng chứng lỗi\n"); return false; }
    MB_POOL_CONFIG_S pc;
    memset(&pc, 0, sizeof(pc));
    pc.u64MBSize = EV_W * EV_H * 3 / 2;
    pc.u32MBCnt = NUM_EV;
    pc.enAllocType = MB_ALLOC_TYPE_DMA;
    pc.enRemapMode = MB_REMAP_MODE_NOCACHE;  // CPU không chạm pixel: RGA ghi, VENC đọc
    ev_pool_ = RK_MPI_MB_CreatePool(&pc);
    for (Ev &e : ev_) {
        e.blk = RK_MPI_MB_GetMB(ev_pool_, pc.u64MBSize, RK_TRUE);
        if (e.blk == MB_INVALID_HANDLE) return false;
        e.rga = importbuffer_fd(RK_MPI_MB_Handle2Fd(e.blk), pc.u64MBSize);
        if (!e.rga) return false;
        VIDEO_FRAME_S &f = e.frame.stVFrame;
        f.u32Width = f.u32VirWidth = EV_W;
        f.u32Height = f.u32VirHeight = EV_H;
        f.enPixelFormat = RK_FMT_YUV420SP;
        f.u32FrameFlag = 160;
        f.pMbBlk = e.blk;
    }
    ev_stream_.pstPack = new VENC_PACK_S();
    return true;
}

int Camera::ev_capture(const Det &box) {
    if (!hi_held_) return -1;
    int idx = -1;
    for (int i = 0; i < NUM_EV && idx < 0; i++) {
        bool expected = false;
        if (ev_[i].busy.compare_exchange_strong(expected, true)) idx = i;
    }
    if (idx < 0) return -1;
    double t0 = now_ms();
    // Đổi box sang tọa độ khung cao, nới 15% mỗi phía, rồi mở khung theo tỉ lệ EV_W:EV_H để không méo hình
    float sx = (float)hi_w_ / cam_w_, sy = (float)hi_h_ / cam_h_;
    float cx = (box.x1 + box.x2) / 2.0f * sx, cy = ((box.y1 + box.y2) / 2.0f - pad_top()) * sy;
    float ch = (box.y2 - box.y1) * sy * 1.3f, cw = (box.x2 - box.x1) * sx * 1.3f;
    ch = std::max(ch, cw * EV_H / EV_W);
    ch = std::min(std::max(ch, 240.0f), (float)hi_h_);
    cw = std::min(ch * EV_W / EV_H, (float)hi_w_);
    int w = even((int)cw), h = even((int)ch);
    int x = even(std::max(0, std::min((int)(cx - cw / 2), hi_w_ - w)));
    int y = even(std::max(0, std::min((int)(cy - ch / 2), hi_h_ - h)));

    const VIDEO_FRAME_S &vf = hi_.stVFrame;
    int src_size = vf.u32VirWidth * vf.u32VirHeight * 3 / 2;
    rga_buffer_handle_t src_h = importbuffer_fd(RK_MPI_MB_Handle2Fd(vf.pMbBlk), src_size);
    rga_buffer_t src = wrapbuffer_handle(src_h, hi_w_, hi_h_, RK_FORMAT_YCbCr_420_SP, vf.u32VirWidth, vf.u32VirHeight);
    rga_buffer_t dst = wrapbuffer_handle(ev_[idx].rga, EV_W, EV_H, RK_FORMAT_YCbCr_420_SP);
    rga_buffer_t pat{};
    im_rect sr = {x, y, w, h}, dr = {0, 0, EV_W, EV_H}, pr{};
    IM_STATUS s = improcess(src, dst, pat, sr, dr, pr, IM_SYNC);
    releasebuffer_handle(src_h);
    ev_crop_ms = now_ms() - t0;
    if (s != IM_STATUS_SUCCESS) {
        printf("[cam] RGA cắt ảnh lỗi: %s (%d,%d %dx%d)\n", imStrError(s), x, y, w, h);
        ev_[idx].busy = false;
        return -1;
    }
    return idx;
}

bool Camera::ev_encode(int i, std::vector<uint8_t> &jpeg) {
    ev_[i].frame.stVFrame.u64PTS = TEST_COMM_GetNowUs();
    if (RK_MPI_VENC_SendFrame(VENC_EV, &ev_[i].frame, 1000) != RK_SUCCESS) return false;
    if (RK_MPI_VENC_GetStream(VENC_EV, &ev_stream_, 1000) != RK_SUCCESS) return false;
    uint8_t *p = (uint8_t *)RK_MPI_MB_Handle2VirAddr(ev_stream_.pstPack->pMbBlk);
    jpeg.assign(p, p + ev_stream_.pstPack->u32Len);
    RK_MPI_VENC_ReleaseStream(VENC_EV, &ev_stream_);
    return true;
}

void Camera::encode(int i, std::vector<uint8_t> *jpeg) {
    Disp &d = disp_[i];
    RK_MPI_SYS_MmzFlushCache(d.blk, RK_FALSE);  // đẩy nét vẽ từ cache CPU ra RAM trước khi VENC (DMA) đọc
    d.frame.stVFrame.u64PTS = TEST_COMM_GetNowUs();
    if (rtsp_on_) RK_MPI_VENC_SendFrame(VENC_H264, &d.frame, -1);
    if (jpeg) RK_MPI_VENC_SendFrame(VENC_JPEG, &d.frame, -1);

    if (rtsp_on_ && RK_MPI_VENC_GetStream(VENC_H264, &stream_, 200) == RK_SUCCESS) {
        rtsp_tx_video(sess_, (uint8_t *)RK_MPI_MB_Handle2VirAddr(stream_.pstPack->pMbBlk), stream_.pstPack->u32Len,
                      stream_.pstPack->u64PTS);
        rtsp_do_event(rtsp_);
        RK_MPI_VENC_ReleaseStream(VENC_H264, &stream_);
    }
    if (jpeg && RK_MPI_VENC_GetStream(VENC_JPEG, &stream_, 200) == RK_SUCCESS) {
        uint8_t *p = (uint8_t *)RK_MPI_MB_Handle2VirAddr(stream_.pstPack->pMbBlk);
        jpeg->assign(p, p + stream_.pstPack->u32Len);
        RK_MPI_VENC_ReleaseStream(VENC_JPEG, &stream_);
    }
}

void Camera::release() {
    if (!inited_) return;
    if (npu_handle_) releasebuffer_handle(npu_handle_);
    for (Disp &d : disp_)
        if (d.rga) releasebuffer_handle(d.rga);
    if (hi_held_) RK_MPI_VI_ReleaseChnFrame(0, 1, &hi_);
    if (hi_w_ > 0) RK_MPI_VI_DisableChn(0, 1);
    for (int chn : {VENC_JPEG, VENC_H264}) {
        if (chn == VENC_H264 && !rtsp_on_) continue;
        RK_MPI_VENC_StopRecvFrame(chn);
        RK_MPI_VENC_DestroyChn(chn);
    }
    RK_MPI_VI_DisableChn(0, 0);
    RK_MPI_VI_DisableDev(0);
    SAMPLE_COMM_ISP_Stop(0);
    for (Disp &d : disp_)
        if (d.blk != MB_INVALID_HANDLE) RK_MPI_MB_ReleaseMB(d.blk);
    if (pool_ != MB_INVALID_POOLID) RK_MPI_MB_DestroyPool(pool_);
    if (rtsp_) rtsp_del_demo(rtsp_);
    RK_MPI_SYS_Exit();
    delete stream_.pstPack;
    inited_ = false;
    printf("[cam] đã giải phóng VI/VENC/ISP\n");
}
