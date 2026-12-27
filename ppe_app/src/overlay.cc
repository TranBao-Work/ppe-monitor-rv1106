#include "overlay.h"

#include <math.h>
#include <stdio.h>

#include <algorithm>

#include "opencv2/imgproc/imgproc.hpp"

// RGB (VENC RK_FMT_RGB888 đọc byte theo thứ tự R,G,B)
static const cv::Scalar COLORS[NUM_CLS] = {{0, 120, 255}, {0, 255, 0}, {255, 0, 0}, {255, 255, 0}};
static const cv::Scalar TEXT_COLORS[NUM_CLS] = {{255, 255, 255}, {0, 0, 0}, {255, 255, 255}, {0, 0, 0}};
static const cv::Scalar RED(255, 0, 0), GREEN(0, 200, 0), BLACK(0, 0, 0), WHITE(255, 255, 255);

static void draw_label(cv::Mat &img, const char *text, int x, int y, const cv::Scalar &bg, const cv::Scalar &fg,
                       double scale) {
    int base = 0;
    cv::Size ts = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, scale, 1, &base);
    int w = even(ts.width + 7), h = even(ts.height + base + 5);
    x = even(std::max(0, std::min(x, img.cols - w)));
    y = even(std::max(0, std::min(y, img.rows - h)));
    cv::rectangle(img, cv::Rect(x, y, w, h), bg, cv::FILLED);
    cv::putText(img, text, cv::Point(x + 3, y + h - base - 2), cv::FONT_HERSHEY_SIMPLEX, scale, fg, 1, cv::LINE_8);
}

void draw_line(cv::Mat &img, const int l[4], bool flip, bool crossed) {
    const cv::Scalar color = crossed ? RED : cv::Scalar(255, 255, 0);
    cv::line(img, cv::Point(l[0], l[1]), cv::Point(l[2], l[3]), color, 2);
    int dx = l[2] - l[0], dy = l[3] - l[1], mx = (l[0] + l[2]) / 2, my = (l[1] + l[3]) / 2;
    float len = sqrtf((float)(dx * dx + dy * dy)), s = (flip ? -1 : 1) * 28.0f / len;
    cv::arrowedLine(img, cv::Point(mx, my), cv::Point(mx + (int)(dy * s), my - (int)(dx * s)), color, 2);
    if (crossed) draw_label(img, "IGNORED WARNING", mx, my + 8, RED, WHITE, 0.4);
}

void draw_detections(cv::Mat &img, const std::vector<Det> &dets, const Verdict &v) {
    char text[48];
    // Box người (to) vẽ trước, box nhỏ vẽ sau để nhãn của chúng không bị nhãn người che
    for (int pass = 0; pass < 2; pass++)
        for (size_t i = 0; i < dets.size(); i++) {
            const Det &d = dets[i];
            if ((d.cls == CLS_PERSON) != (pass == 0)) continue;
            bool bad_person = std::find(v.bad_persons.begin(), v.bad_persons.end(), (int)i) != v.bad_persons.end();
            int x1 = even(d.x1), y1 = even(d.y1), x2 = even(d.x2), y2 = even(d.y2);
            // viền đỏ = người vi phạm luật áo; nhãn luôn là đúng lớp model trả về
            cv::rectangle(img, cv::Rect(x1, y1, x2 - x1, y2 - y1), bad_person ? RED : COLORS[d.cls],
                          d.cls == CLS_PERSON ? 2 : 4);
            snprintf(text, sizeof(text), "%s %.2f", CLASS_NAMES[d.cls], d.score);
            int ly = y1 >= 36 ? y1 - 16 : y1 + 4;
            draw_label(img, text, x1, ly, COLORS[d.cls], TEXT_COLORS[d.cls], 0.4);
            if (bad_person) draw_label(img, "RULE: NO VEST", x1, ly + 16, RED, WHITE, 0.4);  // kết luận của luật
        }
}

void draw_status(cv::Mat &img, bool alarm, const Verdict &v, float fps, double npu_ms, bool idle) {
    char text[64];
    if (alarm) {
        snprintf(text, sizeof(text), "VIOLATION:%s%s", v.no_helmet ? " NO HELMET" : "", v.no_vest ? " NO VEST" : "");
        draw_label(img, text, 0, 0, RED, WHITE, 0.5);
    } else {
        draw_label(img, "PPE OK", 0, 0, GREEN, BLACK, 0.5);
    }
    snprintf(text, sizeof(text), "%s%.1f FPS  NPU %.0f ms", idle ? "IDLE  " : "", fps, npu_ms);
    draw_label(img, text, img.cols, 0, BLACK, WHITE, 0.4);  // draw_label tự kẹp vào mép phải
}
