// Kiểm thử logic vạch ảo bằng box giả lập, chạy trên PC:
//   g++ -std=c++14 -Isrc tests/test_tracker.cc src/tracker.cc src/rules.cc -o /tmp/test_tracker && /tmp/test_tracker
#include <stdio.h>

#include "tracker.h"

static int fails = 0;
static void check(const char *name, long got, long want) {
    bool ok = got == want;
    fails += !ok;
    printf("%s %-58s được %ld, cần %ld\n", ok ? "[OK]  " : "[SAI] ", name, got, want);
}

static Det person(int cx, int h = 120, int y2 = 250) {
    return {CLS_PERSON, 0.8f, cx - 25, y2 - h, cx + 25, y2};
}
static Det head(int cx, int y2 = 250, int h = 120) {
    return {CLS_NO_HELMET, 0.7f, cx - 8, y2 - h + 2, cx + 8, y2 - h + 20};
}

// Một người đi từ x0 tới x1 trong n khung (33 ms/khung), trước đó đứng yên wait khung. bad: thiếu áo; helmet: thiếu mũ
struct Walk {
    int x0, x1, n, wait = 0;
    bool vest = false, helmet = false, alarm = true;
    int comply_at = -1;   // từ khung này trở đi đã mặc đủ đồ bảo hộ
};
static int run(LineTracker &t, const Walk &w, double &clock, std::vector<Crossing> *last = nullptr) {
    int reports = 0;
    std::vector<Crossing> out;
    for (int i = 0; i < w.wait + w.n; i++) {
        int s = i < w.wait ? 0 : i - w.wait;
        int cx = w.x0 + (w.x1 - w.x0) * s / w.n;
        bool ok = w.comply_at >= 0 && i >= w.comply_at;
        std::vector<Det> dets = {person(cx)};
        Verdict v;
        if (w.vest && !ok) v.bad_persons.push_back(0);
        if (w.helmet && !ok) { v.bad_heads.push_back((int)dets.size()); dets.push_back(head(cx)); }
        t.update(dets, v, w.alarm, clock, out);
        reports += (int)out.size();
        if (last && !out.empty()) *last = out;
        clock += 33.3;
    }
    return reports;
}

int main() {
    double clk = 1000;
    {
        LineTracker t;
        Walk w{100, 400, 60}; w.vest = true; w.wait = 90;  // đứng 3 s trước vạch bị cảnh báo rồi mới đi qua
        std::vector<Crossing> c;
        check("thiếu áo, đã cảnh báo 3 s, đi qua vạch: gửi", run(t, w, clk, &c), 1);
        check("  ghi đúng loại thiếu áo", c.empty() ? -1 : c[0].no_vest, 1);
        check("  không ghi nhầm thiếu mũ", c.empty() ? -1 : c[0].no_helmet, 0);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{100, 400, 60}; w.helmet = true; w.wait = 90;
        std::vector<Crossing> c;
        check("thiếu mũ, ghép đầu vào người, đi qua vạch: gửi", run(t, w, clk, &c), 1);
        check("  ghi đúng loại thiếu mũ", c.empty() ? -1 : c[0].no_helmet, 1);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{100, 400, 60}; w.wait = 90;
        check("đủ đồ bảo hộ đi qua vạch: không gửi", run(t, w, clk), 0);
        check("  nhưng vẫn đếm lượt đi vào", t.crossed, 1);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{100, 400, 60}; w.vest = true;  // vi phạm nhưng vạch tới trước khi đủ 2 s
        w.n = 30;
        check("chưa kịp nghe cảnh báo (< 2 s) đã qua vạch: không gửi", run(t, w, clk), 0);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{100, 400, 60}; w.vest = true; w.wait = 90; w.comply_at = 95;
        check("bị cảnh báo, mặc áo vào rồi mới qua vạch: không gửi", run(t, w, clk), 0);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{400, 100, 60}; w.vest = true; w.wait = 90;
        check("đi ngược chiều (từ trong ra): không gửi", run(t, w, clk), 0);
    }
    clk += 5000;
    {
        LineTracker t;
        t.flip = true;
        Walk w{400, 100, 60}; w.vest = true; w.wait = 90;
        check("đổi chiều vạch (--line-flip), đi phải sang trái: gửi", run(t, w, clk), 1);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk a{100, 400, 60}; a.vest = true; a.wait = 90;
        Walk b{400, 100, 60}; b.vest = true;
        Walk c{100, 400, 60}; c.vest = true;
        int n = run(t, a, clk);
        n += run(t, b, clk);
        n += run(t, c, clk);
        check("cùng một người đi vào, ra, vào lại: chỉ gửi 1 lần", n, 1);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{256, 263, 90}; w.vest = true; w.wait = 90;  // đứng ngay trên vạch, box rung nhẹ
        check("đứng rung trên vạch (trong lề 6 px): không gửi", run(t, w, clk), 0);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{300, 400, 30}; w.vest = true; w.wait = 90;  // xuất hiện đã ở bên trong
        check("xuất hiện sẵn bên trong vạch: không gửi", run(t, w, clk), 0);
    }
    clk += 5000;
    {
        LineTracker t;
        Walk w{100, 400, 60}; w.vest = true; w.wait = 90; w.alarm = false;
        check("chưa cảnh báo (ví dụ 2 s đầu khi khởi động): không gửi", run(t, w, clk), 0);
    }
    clk += 5000;
    {
        LineTracker t;  // vạch ngang, đi lên phía xa camera
        t.x1 = 0; t.y1 = 200; t.x2 = 512; t.y2 = 200;
        std::vector<Crossing> out;
        int reports = 0;
        for (int i = 0; i < 150; i++) {
            int y2 = i < 90 ? 270 : 270 - (i - 90) * 2;
            std::vector<Det> dets = {person(256, 120, y2)};
            Verdict v;
            v.bad_persons.push_back(0);
            t.update(dets, v, true, clk, out);
            reports += (int)out.size();
            clk += 33.3;
        }
        check("vạch ngang, chân đi từ dưới lên: gửi", reports, 1);
    }
    clk += 5000;
    {
        // Hai người: chỉ người thiếu áo bị gửi, người đủ đồ bảo hộ đi cùng thì không
        LineTracker t;
        std::vector<Crossing> out;
        int reports = 0, id = -1;
        for (int i = 0; i < 150; i++) {
            int s = i < 90 ? 0 : i - 90;
            std::vector<Det> dets = {person(100 + s * 5), person(40 + s * 5)};
            Verdict v;
            v.bad_persons.push_back(1);
            t.update(dets, v, true, clk, out);
            for (const Crossing &c : out) { reports++; id = c.box.x1; }
            clk += 33.3;
        }
        check("hai người cùng đi, chỉ người vi phạm bị gửi", reports, 1);
        check("  đúng người (box phía sau)", id >= 150 && id < 300, 1);
    }
    printf(fails ? "\n%d kiểm tra SAI\n" : "\nTất cả đều đúng\n", fails);
    return fails != 0;
}
