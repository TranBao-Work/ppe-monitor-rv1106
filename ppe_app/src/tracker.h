// Vạch ảo: theo dõi box person qua các khung bằng IoU, phát hiện người vi phạm đi qua vạch sau khi đã được cảnh báo.
// Chạy trên CPU, không thêm model. Tọa độ theo khung model (512x288).
#pragma once
#include <deque>
#include <vector>

#include "common.h"
#include "rules.h"

struct Crossing {
    Det box;                   // box người ở khung đi qua vạch
    int id;
    bool no_helmet, no_vest;
};

class LineTracker {
public:
    // Vạch P1 -> P2. "Đi vào" = chân đi từ phía d < 0 sang d > 0, với d = -cross(P2-P1, chân-P1)/|P2-P1|.
    // Vạch dọc đi từ trên xuống: đi vào là đi từ trái sang phải màn hình. flip = true đổi chiều.
    int x1 = 256, y1 = 0, x2 = 256, y2 = 288;
    bool flip = false;
    double grace_ms = 2000;     // đã bị cảnh báo ít nhất ngần này mới tính là phớt lờ
    float margin_px = 6;        // chân phải cách vạch quá khoảng này mới đổi phía, chống rung box làm đếm nhầm
    double lost_ms = 1000;      // mất dấu quá khoảng này thì bỏ track
    float min_iou = 0.2f;
    Debounce db;                // cùng debounce với cảnh báo (main chép từ Rules), tính riêng cho từng người

    void update(const std::vector<Det> &dets, const Verdict &v, bool alarm, double t_ms, std::vector<Crossing> &out);
    int active() const { return (int)tracks_.size(); }
    long crossed = 0;           // mọi lượt đi vào, kể cả người không vi phạm (để đối chiếu khi đo)

private:
    struct Track {
        int id;
        Det box;
        int side;               // -1 ngoài, +1 trong, 0 chưa rõ
        double t_seen, t_bad = 0;   // t_bad: lúc bắt đầu vi phạm liên tục (0 = không vi phạm)
        bool reported = false;
        std::deque<uint8_t> hist;   // db.win() khung gần nhất: bit 0 thiếu mũ, bit 1 thiếu áo
    };
    std::vector<Track> tracks_;
    int next_id_ = 1;
    int side_of(const Det &d, int prev) const;
};
