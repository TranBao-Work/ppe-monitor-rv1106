// Benchmark NPU cho model RKNN trên RV1106 (zero-copy API).
// Usage: bench_npu <model.rknn> [loops=100] [input.rgb] [out_dir]
//   input.rgb: ảnh RGB uint8 thô, đúng HxWx3 của model (đã letterbox). Không có thì dùng ảnh đen.
//   out_dir  : dump output int8 (layout native NHWC) + file attrs.txt để so sánh trên PC.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "rknn_api.h"

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static void *read_file(const char *path, long *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = malloc(*size);
    if (fread(buf, 1, *size, f) != (size_t)*size) { free(buf); buf = NULL; }
    fclose(f);
    return buf;
}

static long vm_rss_kb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    char line[128];
    long kb = -1;
    while (f && fgets(line, sizeof(line), f))
        if (!strncmp(line, "VmRSS:", 6)) sscanf(line + 6, "%ld", &kb);
    if (f) fclose(f);
    return kb;
}

static void print_attr(const char *tag, rknn_tensor_attr *a) {
    printf("%s[%d] %-8s dims=[%d,%d,%d,%d] fmt=%s type=%s zp=%d scale=%f size=%d size_with_stride=%d w_stride=%d\n",
           tag, a->index, a->name, a->dims[0], a->dims[1], a->dims[2], a->dims[3],
           get_format_string(a->fmt), get_type_string(a->type), a->zp, a->scale,
           a->size, a->size_with_stride, a->w_stride);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("Usage: %s <model.rknn> [loops=100] [input.rgb] [out_dir]\n", argv[0]);
        return 1;
    }
    int loops = argc > 2 ? atoi(argv[2]) : 100;
    long model_size = 0;
    void *model = read_file(argv[1], &model_size);
    if (!model) { printf("không đọc được %s\n", argv[1]); return 1; }

    long rss0 = vm_rss_kb();
    rknn_context ctx;
    double t0 = now_ms();
    int ret = rknn_init(&ctx, model, model_size, 0, NULL);
    double t_init = now_ms() - t0;
    if (ret < 0) { printf("rknn_init lỗi %d\n", ret); return 1; }

    rknn_sdk_version ver;
    rknn_query(ctx, RKNN_QUERY_SDK_VERSION, &ver, sizeof(ver));
    printf("sdk=%s driver=%s | model %.2f MB | init %.1f ms\n", ver.api_version, ver.drv_version,
           model_size / 1e6, t_init);

    rknn_mem_size mem;
    if (rknn_query(ctx, RKNN_QUERY_MEM_SIZE, &mem, sizeof(mem)) == 0)
        printf("mem: weight=%.2f MB internal=%.2f MB dma_total=%.2f MB\n", mem.total_weight_size / 1e6,
               mem.total_internal_size / 1e6, mem.total_dma_allocated_size / 1e6);

    rknn_input_output_num io;
    rknn_query(ctx, RKNN_QUERY_IN_OUT_NUM, &io, sizeof(io));

    rknn_tensor_attr in_attr;
    memset(&in_attr, 0, sizeof(in_attr));
    in_attr.index = 0;
    rknn_query(ctx, RKNN_QUERY_NATIVE_INPUT_ATTR, &in_attr, sizeof(in_attr));
    print_attr("in ", &in_attr);
    in_attr.type = RKNN_TENSOR_UINT8;
    in_attr.fmt = RKNN_TENSOR_NHWC;
    rknn_tensor_mem *in_mem = rknn_create_mem(ctx, in_attr.size_with_stride);

    // Input: dims NHWC = [1, H, W, 3]; mỗi hàng trong bộ nhớ NPU dài w_stride pixel
    int H = in_attr.dims[1], W = in_attr.dims[2], C = in_attr.dims[3];
    int stride = (in_attr.w_stride ? in_attr.w_stride : W) * C;
    memset(in_mem->virt_addr, 0, in_attr.size_with_stride);
    if (argc > 3) {
        long sz = 0;
        unsigned char *rgb = read_file(argv[3], &sz);
        if (!rgb || sz != (long)H * W * C) { printf("input.rgb phải có %d byte\n", H * W * C); return 1; }
        for (int y = 0; y < H; y++)
            memcpy((unsigned char *)in_mem->virt_addr + y * stride, rgb + y * W * C, W * C);
        free(rgb);
    }
    if ((ret = rknn_set_io_mem(ctx, in_mem, &in_attr)) < 0) { printf("set input mem lỗi %d\n", ret); return 1; }

    rknn_tensor_attr out_attr[8];
    rknn_tensor_mem *out_mem[8];
    for (uint32_t i = 0; i < io.n_output && i < 8; i++) {
        memset(&out_attr[i], 0, sizeof(rknn_tensor_attr));
        out_attr[i].index = i;
        rknn_query(ctx, RKNN_QUERY_NATIVE_NHWC_OUTPUT_ATTR, &out_attr[i], sizeof(rknn_tensor_attr));
        print_attr("out", &out_attr[i]);
        out_mem[i] = rknn_create_mem(ctx, out_attr[i].size_with_stride);
        if ((ret = rknn_set_io_mem(ctx, out_mem[i], &out_attr[i])) < 0) { printf("set output mem lỗi %d\n", ret); return 1; }
    }

    for (int i = 0; i < 5; i++) rknn_run(ctx, NULL);  // warm-up
    double tmin = 1e9, tmax = 0, tsum = 0;
    for (int i = 0; i < loops; i++) {
        double t = now_ms();
        if ((ret = rknn_run(ctx, NULL)) < 0) { printf("rknn_run lỗi %d\n", ret); return 1; }
        t = now_ms() - t;
        tsum += t;
        if (t < tmin) tmin = t;
        if (t > tmax) tmax = t;
    }
    printf("rknn_run x%d: avg %.2f ms (min %.2f, max %.2f) -> %.1f FPS\n", loops,
           tsum / loops, tmin, tmax, 1000.0 * loops / tsum);
    printf("RSS: %ld KB trước init, %ld KB sau chạy\n", rss0, vm_rss_kb());

    if (argc > 4) {
        char path[512];
        snprintf(path, sizeof(path), "%s/attrs.txt", argv[4]);
        FILE *fa = fopen(path, "w");
        for (uint32_t i = 0; i < io.n_output && i < 8; i++) {
            rknn_tensor_attr *a = &out_attr[i];
            // Dữ liệu hợp lệ là `size` byte NHWC liền nhau; size_with_stride chỉ là kích thước cấp phát
            fprintf(fa, "%s %d %d %d %d %d %f %d\n", a->name, a->dims[0], a->dims[1], a->dims[2], a->dims[3],
                    a->zp, a->scale, a->size);
            snprintf(path, sizeof(path), "%s/out_%u.bin", argv[4], i);
            FILE *fo = fopen(path, "wb");
            fwrite(out_mem[i]->virt_addr, 1, a->size, fo);
            fclose(fo);
        }
        fclose(fa);
        printf("dump output -> %s\n", argv[4]);
    }

    for (uint32_t i = 0; i < io.n_output && i < 8; i++) rknn_destroy_mem(ctx, out_mem[i]);
    rknn_destroy_mem(ctx, in_mem);
    rknn_destroy(ctx);
    free(model);
    return 0;
}
