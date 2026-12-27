// YOLO26n trên NPU RV1106: runtime 2.3.2, zero-copy, decode head one2one (6 output INT8 NHWC)
#pragma once
#include <vector>

#include "common.h"
#include "rknn_api.h"

class Detector {
public:
    // noncached_input: cấp bộ nhớ input không cache để RGA (DMA) ghi vào mà không lệch với cache CPU
    bool init(const char *model_path, bool noncached_input = false);
    void release();

    int width() const { return w_; }
    int height() const { return h_; }
    uint8_t *input() const { return (uint8_t *)in_mem_->virt_addr; }  // RGB HWC, mỗi hàng stride() byte
    int stride() const { return stride_; }
    int input_fd() const { return in_mem_->fd; }
    int input_size() const { return in_mem_->size; }

    // rknn_run + decode; dedup_iou > 0: bỏ box cùng lớp trùng nhau (head one2one đôi khi ra 2 box trên một đầu)
    void run(float conf, float dedup_iou, std::vector<Det> &out);
    double npu_ms = 0, post_ms = 0;

private:
    rknn_context ctx_ = 0;
    rknn_tensor_attr in_attr_{}, out_attr_[6]{};
    rknn_tensor_mem *in_mem_ = nullptr, *out_mem_[6]{};
    void *model_ = nullptr;
    int w_ = 0, h_ = 0, stride_ = 0;
};
