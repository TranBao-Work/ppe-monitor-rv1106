// Kiểm thử luật vi phạm + debounce bằng box giả lập, chạy trên PC:
//   g++ -std=c++14 -Isrc tests/test_rules.cc src/rules.cc -o /tmp/test_rules && /tmp/test_rules
#include <stdio.h>

#include <functional>

#include "rules.h"

static int fails = 0;
static void check(const char *name, long got, long want) {
    bool ok = got == want;
    fails += !ok;
    printf("%s %-62s được %ld, cần %ld\n", ok ? "[OK]  " : "[SAI] ", name, got, want);
}

static Det person(int x1, int x2 = -1) { return {CLS_PERSON, 0.8f, x1, 60, x2 < 0 ? x1 + 60 : x2, 260}; }
static Det vest_on(const Det &p) { return {CLS_VEST, 0.7f, p.x1 + 10, p.y1 + 40, p.x2 - 10, p.y1 + 100}; }
static Det head_bare(const Det &p) { return {CLS_NO_HELMET, 0.6f, p.x1 + 20, p.y1, p.x1 + 40, p.y1 + 20}; }

// Chạy n khung 30 FPS; frame(i) trả về các box của khung i. Trả về khung đầu tiên bật cảnh báo (-1 nếu không bật).
static int run(Rules &r, int n, const std::function<std::vector<Det>(int)> &frame, double &clk, int *on_frames = nullptr) {
    int first = -1, on = 0;
    for (int i = 0; i < n; i++) {
        bool a = r.update(r.evaluate(frame(i)), clk, 0);
        if (a && first < 0) first = i;
        on += a;
        clk += 33.3;
    }
    if (on_frames) *on_frames = on;
    return first;
}

int main() {
    double clk = 0;
    Det p = person(200);
    {
        Rules r;
        int first = run(r, 90, [&](int i) {
            std::vector<Det> d = {p};
            if (i % 3) d.push_back(vest_on(p));  // cứ 3 khung model lỡ mất áo 1 khung
            return d;
        }, clk);
        check("có áo, model lỡ mất áo 1/3 số khung trong 3 s: không báo", first, -1);
    }
    clk += 5000;
    {
        Rules r;
        int first = run(r, 90, [&](int i) {
            std::vector<Det> d = {p};
            if (i < 30 || i >= 38) d.push_back(vest_on(p));  // mất áo 8 khung liền (~0.27 s)
            return d;
        }, clk);
        check("có áo, mất áo 8 khung liền: không báo", first, -1);
    }
    clk += 5000;
    {
        Rules r;
        int first = run(r, 60, [&](int) { return std::vector<Det>{p}; }, clk);
        check("thiếu áo thật: báo ở khung thứ 12 (~0.4 s)", first, 11);
        check("  sự kiện ghi thiếu áo", r.events.front().no_vest, 1);
        check("  không ghi nhầm thiếu mũ", r.events.front().no_helmet, 0);
    }
    clk += 5000;
    {
        Rules r;
        int first = run(r, 90, [&](int) { return std::vector<Det>{person(0, 80)}; }, clk);
        check("người chạm mép trái, không thấy áo: không báo", first, -1);
        first = run(r, 90, [&](int) { return std::vector<Det>{person(430, 511)}; }, clk);
        check("người chạm mép phải, không thấy áo: không báo", first, -1);
        first = run(r, 30, [&](int) { Det q = person(0, 80); return std::vector<Det>{q, head_bare(q)}; }, clk);
        check("người chạm mép nhưng thấy đầu trần: vẫn báo thiếu mũ", first, 2);
    }
    clk += 5000;
    {
        Rules r;
        int first = run(r, 90, [&](int) { return std::vector<Det>{{CLS_PERSON, 0.8f, 200, 190, 230, 260}}; }, clk);
        check("người nhỏ hơn 80 px, không thấy áo: không báo", first, -1);
    }
    clk += 5000;
    {
        Rules r;  // người ở cuối hành lang: đầu 5 px (đo thực tế: đầu 6x4, 8x5 ở người cao 49-56 px)
        Det far = {CLS_PERSON, 0.6f, 300, 150, 320, 205}, h5 = {CLS_NO_HELMET, 0.5f, 306, 150, 314, 155};
        int first = run(r, 60, [&](int) { return std::vector<Det>{far, h5}; }, clk);
        check("đầu trần ở quá xa (đầu cao 5 px < 7): không báo", first, -1);
        Det h7 = {CLS_NO_HELMET, 0.5f, 306, 150, 314, 157};
        first = run(r, 30, [&](int) { return std::vector<Det>{far, h7}; }, clk);
        check("đầu cao đúng 7 px: báo", first, 2);
    }
    clk += 5000;
    {
        Rules r;
        int first = run(r, 30, [&](int) { return std::vector<Det>{p, vest_on(p), head_bare(p)}; }, clk);
        check("thiếu mũ: báo nhanh ở khung thứ 3 (~0.1 s)", first, 2);
    }
    clk += 5000;
    {
        Rules r;
        run(r, 60, [&](int i) {
            std::vector<Det> d = {p, head_bare(p)};
            if (i % 3) d.push_back(vest_on(p));
            return d;
        }, clk);
        check("thiếu mũ, áo bị nhiễu 1/3 khung: sự kiện chỉ ghi thiếu mũ", r.events.front().no_vest, 0);
    }
    clk += 5000;
    {
        Rules r;
        run(r, 60, [&](int) { return std::vector<Det>{p}; }, clk);
        int on = 0;
        run(r, 15, [&](int) { return std::vector<Det>{p, vest_on(p)}; }, clk, &on);
        check("mặc áo vào: 0.5 s sau vẫn còn cảnh báo", r.alarm(), 1);
        run(r, 45, [&](int) { return std::vector<Det>{p, vest_on(p)}; }, clk, &on);
        check("  tắt trước 2 s", r.alarm(), 0);
        check("  chỉ 1 sự kiện", r.events_total, 1);
    }
    printf(fails ? "\n%d kiểm tra SAI\n" : "\nTất cả đều đúng\n", fails);
    return fails != 0;
}
