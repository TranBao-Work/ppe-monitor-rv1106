#include "rules.h"

#include <algorithm>

Verdict Rules::evaluate(const std::vector<Det> &dets) const {
    Verdict v;
    for (const Det &d : dets) v.counts[d.cls]++;
    for (size_t i = 0; i < dets.size(); i++)
        if (dets[i].cls == CLS_NO_HELMET && dets[i].y2 - dets[i].y1 >= min_head_h) v.bad_heads.push_back((int)i);
    v.no_helmet = !v.bad_heads.empty();

    for (size_t i = 0; i < dets.size(); i++) {
        const Det &p = dets[i];
        if (p.cls != CLS_PERSON || p.y2 - p.y1 < min_person_h) continue;
        if (p.x1 <= edge_px || p.x2 >= frame_w - 1 - edge_px) continue;  // bị cắt ở mép: không thấy đủ thân
        int ux1 = p.x1, uy1 = p.y1, ux2 = p.x2, uy2 = p.y1 + (p.y2 - p.y1) / 2;  // nửa trên box người
        bool has_vest = false;
        for (const Det &d : dets) {
            if (d.cls != CLS_VEST) continue;
            int ix = std::min(ux2, d.x2) - std::max(ux1, d.x1), iy = std::min(uy2, d.y2) - std::max(uy1, d.y1);
            float area = (float)(d.x2 - d.x1) * (d.y2 - d.y1);
            if (ix > 0 && iy > 0 && area > 0 && ix * iy / area >= vest_ioa) { has_vest = true; break; }
        }
        if (!has_vest) v.bad_persons.push_back((int)i);
    }
    v.no_vest = !v.bad_persons.empty();
    return v;
}

bool Rules::update(const Verdict &v, double t_ms, double app_start_ms) {
    hist_.push_back((v.no_helmet ? 1 : 0) | (v.no_vest ? 2 : 0));
    if ((int)hist_.size() > db.win()) hist_.pop_front();
    int n_helmet = 0, n_vest = 0, n = (int)hist_.size();
    for (int i = 0; i < n; i++) {
        uint8_t f = hist_[i];
        if (i >= n - db.helmet_win) n_helmet += f & 1;
        if (i >= n - db.vest_win) n_vest += (f >> 1) & 1;
    }
    helmet_on_ = n_helmet >= db.helmet_on;
    vest_on_ = n_vest >= db.vest_on;
    // Giữ cảnh báo khi còn vi phạm: thiếu mũ chỉ cần khung này còn box no_helmet; thiếu áo cần >= 1/3 cửa sổ,
    // để vài khung lẻ không thấy áo không kéo dài cảnh báo mãi
    if (helmet_on_ || vest_on_ || (alarm_ && (v.no_helmet || n_vest * 3 >= db.vest_win))) last_violation_ms_ = t_ms;

    double t_s = (t_ms - app_start_ms) / 1000.0;
    if (!alarm_ && (helmet_on_ || vest_on_)) {
        alarm_ = true;
        events_total++;
        events.push_front({t_s, 0, helmet_on_, vest_on_, true});
        if (events.size() > 20) events.pop_back();
    } else if (alarm_ && t_ms - last_violation_ms_ >= off_ms) {
        alarm_ = false;
        if (!events.empty()) events.front().open = false;
    }
    if (!events.empty() && events.front().open) {
        Event &e = events.front();
        e.dur_s = t_s - e.start_s;
        e.no_helmet |= helmet_on_;  // chỉ loại đã qua debounce, một khung nhiễu không đổi câu loa đọc
        e.no_vest |= vest_on_;
    }
    return alarm_;
}
