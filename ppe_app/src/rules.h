// Luật vi phạm PPE + debounce + nhật ký sự kiện
#pragma once
#include <deque>
#include <vector>

#include "common.h"

struct Verdict {
    bool no_helmet = false;          // có ít nhất một box no_helmet đủ lớn (min_head_h)
    bool no_vest = false;            // có người đủ lớn mà không có vest ở nửa trên
    int counts[NUM_CLS] = {};
    std::vector<int> bad_persons;    // chỉ số box person thiếu áo (để tô đỏ)
    std::vector<int> bad_heads;      // chỉ số box no_helmet đủ lớn để tính là vi phạm
    bool any() const { return no_helmet || no_vest; }
};

struct Event {
    double start_s;   // giây kể từ lúc app khởi động
    double dur_s;     // còn đang diễn ra: thời gian tới hiện tại
    bool no_helmet, no_vest, open;
};

// Debounce riêng từng loại: thiếu mũ có box no_helmet rõ ràng nên bật nhanh; thiếu áo là suy ra từ việc KHÔNG thấy
// box vest, chỉ cần model lỡ mất áo vài khung là báo nhầm, nên phải kéo dài hơn mới tính (12/15 khung ~ 0.4 s ở 30 FPS).
struct Debounce {
    int helmet_on = 3, helmet_win = 5;  // >= helmet_on trong helmet_win khung gần nhất có no_helmet
    int vest_on = 12, vest_win = 15;    // >= vest_on trong vest_win khung gần nhất có người thiếu áo
    int win() const { return helmet_win > vest_win ? helmet_win : vest_win; }
};

class Rules {
public:
    int min_person_h = 80;        // px; người thấp hơn (bị cắt ở mép, ở quá xa) không xét luật áo
    int min_head_h = 7;           // px; đầu không mũ thấp hơn (người ở quá xa) không tính vi phạm
    int frame_w = 512, edge_px = 3; // người chạm mép trái/phải (chỉ thấy một phần thân) không xét luật áo
    float vest_ioa = 0.3f;        // IoA của box vest trên nửa trên box người
    Debounce db;
    double off_ms = 1000;         // tắt sau off_ms không còn vi phạm

    Verdict evaluate(const std::vector<Det> &dets) const;
    bool update(const Verdict &v, double t_ms, double app_start_ms);  // trả về trạng thái cảnh báo
    bool alarm() const { return alarm_; }
    bool helmet_on() const { return helmet_on_; }  // loại vi phạm đã qua debounce ở khung gần nhất
    bool vest_on() const { return vest_on_; }

    int events_total = 0;
    std::deque<Event> events;     // 20 sự kiện gần nhất, mới nhất ở đầu

private:
    std::deque<uint8_t> hist_;    // bit 0 thiếu mũ, bit 1 thiếu áo; khung mới nhất ở cuối
    double last_violation_ms_ = 0;
    bool alarm_ = false, helmet_on_ = false, vest_on_ = false;
};
