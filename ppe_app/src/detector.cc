#include "detector.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

const char *CLASS_NAMES[NUM_CLS] = {"person", "helmet", "no_helmet", "vest"};

bool Detector::init(const char *path, bool noncached_input) {
    FILE *f = fopen(path, "rb");
    if (!f) { printf("[npu] không mở được %s\n", path); return false; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    model_ = malloc(size);
    if (fread(model_, 1, size, f) != (size_t)size) { fclose(f); return false; }
    fclose(f);
    if (rknn_init(&ctx_, model_, size, 0, NULL) < 0) { printf("[npu] rknn_init lỗi\n"); return false; }

    rknn_sdk_version ver;
    if (rknn_query(ctx_, RKNN_QUERY_SDK_VERSION, &ver, sizeof(ver)) == 0)
        printf("[npu] runtime %s, driver %s\n", ver.api_version, ver.drv_version);

    // RV1106 chỉ hỗ trợ zero-copy: input UINT8 NHWC, output INT8 NHWC native
    rknn_query(ctx_, RKNN_QUERY_NATIVE_INPUT_ATTR, &in_attr_, sizeof(in_attr_));
    in_attr_.type = RKNN_TENSOR_UINT8;
    in_attr_.fmt = RKNN_TENSOR_NHWC;
    h_ = in_attr_.dims[1];
    w_ = in_attr_.dims[2];
    stride_ = (in_attr_.w_stride ? in_attr_.w_stride : w_) * 3;
    // Không dùng rknn_create_mem_from_fd với buffer ngoài: rknn_run tự sync cache và driver NPU 0.9.2 oops (NULL)
    in_mem_ = noncached_input ? rknn_create_mem2(ctx_, in_attr_.size_with_stride, RKNN_FLAG_MEMORY_NON_CACHEABLE)
                              : rknn_create_mem(ctx_, in_attr_.size_with_stride);
    memset(in_mem_->virt_addr, 114, in_attr_.size_with_stride);  // màu pad letterbox giống lúc train
    rknn_set_io_mem(ctx_, in_mem_, &in_attr_);
    for (int i = 0; i < 6; i++) {
        out_attr_[i].index = i;
        rknn_query(ctx_, RKNN_QUERY_NATIVE_NHWC_OUTPUT_ATTR, &out_attr_[i], sizeof(rknn_tensor_attr));
        out_mem_[i] = rknn_create_mem(ctx_, out_attr_[i].size_with_stride);
        rknn_set_io_mem(ctx_, out_mem_[i], &out_attr_[i]);
    }
    printf("[npu] model %s: input %dx%d\n", path, w_, h_);
    return true;
}

static float iou(const Det &a, const Det &b) {
    int ix = std::min(a.x2, b.x2) - std::max(a.x1, b.x1), iy = std::min(a.y2, b.y2) - std::max(a.y1, b.y1);
    if (ix <= 0 || iy <= 0) return 0;
    float inter = (float)ix * iy;
    return inter / ((a.x2 - a.x1) * (a.y2 - a.y1) + (b.x2 - b.x1) * (b.y2 - b.y1) - inter);
}

void Detector::run(float conf, float dedup_iou, std::vector<Det> &out) {
    double t0 = now_ms();
    rknn_run(ctx_, NULL);
    double t1 = now_ms();
    npu_ms = t1 - t0;

    // Decode: box = (cx - l, cy - t, cx + r, cy + b) * stride, cx = x + 0.5; dữ liệu hợp lệ là H*W*C byte liền nhau
    out.clear();
    for (int lv = 0; lv < 3; lv++) {
        const rknn_tensor_attr &ab = out_attr_[2 * lv], &ac = out_attr_[2 * lv + 1];
        const int8_t *qb = (int8_t *)out_mem_[2 * lv]->virt_addr, *qc = (int8_t *)out_mem_[2 * lv + 1]->virt_addr;
        int H = ab.dims[1], W = ab.dims[2], stride = w_ / W;
        // so sánh ở miền INT8 để bỏ nhanh ô dưới ngưỡng
        int qthr = (int)(conf / ac.scale + ac.zp);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const int8_t *c = qc + (y * W + x) * NUM_CLS;
                int k = 0;
                for (int j = 1; j < NUM_CLS; j++) if (c[j] > c[k]) k = j;
                if (c[k] < qthr) continue;
                float score = (c[k] - ac.zp) * ac.scale;
                if (score < conf) continue;
                const int8_t *b = qb + (y * W + x) * 4;
                float d[4];
                for (int j = 0; j < 4; j++) d[j] = (b[j] - ab.zp) * ab.scale;
                Det det;
                det.cls = k;
                det.score = score;
                det.x1 = std::max(0, (int)((x + 0.5f - d[0]) * stride));
                det.y1 = std::max(0, (int)((y + 0.5f - d[1]) * stride));
                det.x2 = std::min(w_ - 1, (int)((x + 0.5f + d[2]) * stride));
                det.y2 = std::min(h_ - 1, (int)((y + 0.5f + d[3]) * stride));
                if (det.x2 > det.x1 && det.y2 > det.y1) out.push_back(det);
            }
    }
    if (dedup_iou > 0 && out.size() > 1) {
        std::sort(out.begin(), out.end(), [](const Det &a, const Det &b) { return a.score > b.score; });
        std::vector<Det> keep;
        for (const Det &d : out) {
            bool dup = false;
            for (const Det &k : keep)
                if (k.cls == d.cls && iou(k, d) > dedup_iou) { dup = true; break; }
            if (!dup) keep.push_back(d);
        }
        out.swap(keep);
    }
    post_ms = now_ms() - t1;
}

void Detector::release() {
    if (!ctx_) return;
    for (int i = 0; i < 6; i++)
        if (out_mem_[i]) rknn_destroy_mem(ctx_, out_mem_[i]);
    if (in_mem_) rknn_destroy_mem(ctx_, in_mem_);
    rknn_destroy(ctx_);
    ctx_ = 0;
    free(model_);
    model_ = nullptr;
}
