// Vẽ box, nhãn và thanh trạng thái lên khung RGB (màu bão hòa, nét dày, tọa độ chẵn để giữ màu sau nén 4:2:0)
#pragma once
#include <vector>

#include "common.h"
#include "opencv2/core/core.hpp"
#include "rules.h"

// Vạch ảo P1-P2 và mũi tên chỉ chiều "đi vào"; crossed: đổi đỏ khi vừa có người phớt lờ cảnh báo qua vạch
void draw_line(cv::Mat &img, const int line[4], bool flip, bool crossed);
void draw_detections(cv::Mat &img, const std::vector<Det> &dets, const Verdict &v);
void draw_status(cv::Mat &img, bool alarm, const Verdict &v, float fps, double npu_ms, bool idle);
