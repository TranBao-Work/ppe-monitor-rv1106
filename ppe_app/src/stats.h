// Đo thời gian từng bước của pipeline + tài nguyên hệ thống (/proc, /sys)
#pragma once

enum Stage { ST_WAIT, ST_PRE, ST_NPU, ST_POST, ST_DRAW, ST_ENC, ST_TOTAL, NUM_STAGES };
extern const char *STAGE_NAMES[NUM_STAGES];

// Trung bình trượt (EMA) thời gian từng bước, ms
struct StageTimes {
    double ms[NUM_STAGES] = {};
    void add(Stage s, double v) { ms[s] = ms[s] == 0 ? v : 0.9 * ms[s] + 0.1 * v; }
};

// Số liệu hệ thống, cập nhật khoảng 1 lần/giây
struct SysMonitor {
    float cpu_pct = 0, app_cpu_pct = 0, app_rss_mb = 0, mem_avail_mb = 0, mem_total_mb = 0, temp_c = 0;
    int npu_load_pct = 0;
    void sample();

private:
    unsigned long long last_total_ = 0, last_idle_ = 0, last_app_ = 0;
};
