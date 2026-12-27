#include "tracker.h"

#include <math.h>

#include <algorithm>

static float iou(const Det &a, const Det &b) {
    int ix = std::min(a.x2, b.x2) - std::max(a.x1, b.x1), iy = std::min(a.y2, b.y2) - std::max(a.y1, b.y1);
    if (ix <= 0 || iy <= 0) return 0;
    float inter = (float)ix * iy;
    return inter / ((a.x2 - a.x1) * (a.y2 - a.y1) + (b.x2 - b.x1) * (b.y2 - b.y1) - inter);
}

int LineTracker::side_of(const Det &b, int prev) const {
    float fx = (b.x1 + b.x2) / 2.0f, fy = (float)b.y2;  // chân = giữa cạnh dưới box
    float dx = x2 - x1, dy = y2 - y1;
    float d = -(dx * (fy - y1) - dy * (fx - x1)) / sqrtf(dx * dx + dy * dy);
    if (flip) d = -d;
    return d > margin_px ? 1 : d < -margin_px ? -1 : prev;
}

void LineTracker::update(const std::vector<Det> &dets, const Verdict &v, bool alarm, double t_ms,
                         std::vector<Crossing> &out) {
    out.clear();
    std::vector<int> persons;
    std::vector<uint8_t> flags(dets.size(), 0);
    for (size_t i = 0; i < dets.size(); i++)
        if (dets[i].cls == CLS_PERSON) persons.push_back((int)i);
    for (int i : v.bad_persons) flags[i] |= 2;
    // Ghép đầu không mũ vào người: tâm đầu nằm trong nửa trên box người; nhiều người thì lấy box nhỏ nhất
    for (int hi : v.bad_heads) {  // chỉ đầu đủ lớn, cùng ngưỡng với luật cảnh báo
        const Det &d = dets[hi];
        int cx = (d.x1 + d.x2) / 2, cy = (d.y1 + d.y2) / 2, best = -1, best_area = 0;
        for (int p : persons) {
            const Det &b = dets[p];
            if (cx < b.x1 || cx > b.x2 || cy < b.y1 || cy > (b.y1 + b.y2) / 2) continue;
            int area = (b.x2 - b.x1) * (b.y2 - b.y1);
            if (best < 0 || area < best_area) { best = p; best_area = area; }
        }
        if (best >= 0) flags[best] |= 1;
    }

    // Ghép tham lam theo IoU giảm dần
    struct Pair { float iou; int t, p; };
    std::vector<Pair> pairs;
    for (size_t t = 0; t < tracks_.size(); t++)
        for (size_t p = 0; p < persons.size(); p++) {
            float o = iou(tracks_[t].box, dets[persons[p]]);
            if (o >= min_iou) pairs.push_back({o, (int)t, (int)p});
        }
    std::sort(pairs.begin(), pairs.end(), [](const Pair &a, const Pair &b) { return a.iou > b.iou; });
    std::vector<char> t_used(tracks_.size(), 0), p_used(persons.size(), 0);
    auto step = [&](Track &tr, int di) {
        const Det &b = dets[di];
        tr.box = b;
        tr.t_seen = t_ms;
        tr.hist.push_back(flags[di]);
        if ((int)tr.hist.size() > db.win()) tr.hist.pop_front();
        int helmet = 0, vest = 0, n = (int)tr.hist.size();
        for (int i = 0; i < n; i++) {
            if (i >= n - db.helmet_win) helmet += tr.hist[i] & 1;
            if (i >= n - db.vest_win) vest += (tr.hist[i] >> 1) & 1;
        }
        // Cùng debounce với cảnh báo, tính riêng cho người này
        bool no_helmet = helmet >= db.helmet_on, no_vest = vest >= db.vest_on;
        if (no_helmet || no_vest) { if (tr.t_bad == 0) tr.t_bad = t_ms; } else tr.t_bad = 0;
        int side = side_of(b, tr.side);
        if (tr.side == -1 && side == 1) {
            crossed++;
            if (!tr.reported && tr.t_bad > 0 && alarm && t_ms - tr.t_bad >= grace_ms) {
                out.push_back({b, tr.id, no_helmet, no_vest});
                tr.reported = true;  // mỗi người gửi một lần
            }
        }
        tr.side = side;
    };
    for (const Pair &m : pairs) {
        if (t_used[m.t] || p_used[m.p]) continue;
        t_used[m.t] = p_used[m.p] = 1;
        step(tracks_[m.t], persons[m.p]);
    }
    tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(),
                                 [&](const Track &tr) { return t_ms - tr.t_seen > lost_ms; }),
                  tracks_.end());
    for (size_t p = 0; p < persons.size(); p++) {
        if (p_used[p]) continue;
        Track tr{};
        tr.id = next_id_++;
        tr.box = dets[persons[p]];
        tr.side = 0;
        tr.t_seen = t_ms;
        tracks_.push_back(tr);
        step(tracks_.back(), persons[p]);
    }
}
