// Kiểu dữ liệu và tiện ích dùng chung cho các module của ppe_app
#pragma once
#include <stdint.h>
#include <time.h>

enum { CLS_PERSON, CLS_HELMET, CLS_NO_HELMET, CLS_VEST, NUM_CLS };
extern const char *CLASS_NAMES[NUM_CLS];

struct Det {
    int cls;
    float score;
    int x1, y1, x2, y2;  // pixel trong ảnh input model
};

inline double now_ms() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

// Căn về số chẵn: khối màu 2x2 của H.264/JPEG 4:2:0 nằm trọn trong nét vẽ -> không trộn màu nền
inline int even(int v) { return v & ~1; }
