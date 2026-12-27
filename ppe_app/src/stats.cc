#include "stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *STAGE_NAMES[NUM_STAGES] = {"camera_wait", "preprocess", "npu", "postprocess", "draw", "encode", "total"};

void SysMonitor::sample() {
    char line[256];
    FILE *f = fopen("/proc/stat", "r");
    if (f) {
        unsigned long long v[8] = {};
        if (fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6],
                   &v[7]) == 8) {
            unsigned long long total = 0;
            for (unsigned long long x : v) total += x;
            unsigned long long idle = v[3] + v[4];
            if (last_total_ && total > last_total_)
                cpu_pct = 100.0f * (1.0f - (float)(idle - last_idle_) / (total - last_total_));
            // CPU của riêng app: utime + stime trong /proc/self/stat (cùng đơn vị jiffies, board 1 nhân)
            FILE *s = fopen("/proc/self/stat", "r");
            if (s) {
                unsigned long ut = 0, st = 0;
                if (fscanf(s, "%*d %*s %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &ut, &st) == 2) {
                    unsigned long long app = ut + st;
                    if (last_total_ && total > last_total_)
                        app_cpu_pct = 100.0f * (app - last_app_) / (total - last_total_);
                    last_app_ = app;
                }
                fclose(s);
            }
            last_total_ = total;
            last_idle_ = idle;
        }
        fclose(f);
    }
    if ((f = fopen("/proc/self/status", "r"))) {
        while (fgets(line, sizeof(line), f))
            if (!strncmp(line, "VmRSS:", 6)) app_rss_mb = atof(line + 6) / 1024;
        fclose(f);
    }
    if ((f = fopen("/proc/meminfo", "r"))) {
        while (fgets(line, sizeof(line), f)) {
            if (!strncmp(line, "MemTotal:", 9)) mem_total_mb = atof(line + 9) / 1024;
            if (!strncmp(line, "MemAvailable:", 13)) mem_avail_mb = atof(line + 13) / 1024;
        }
        fclose(f);
    }
    if ((f = fopen("/sys/class/thermal/thermal_zone0/temp", "r"))) {
        int t;
        if (fscanf(f, "%d", &t) == 1) temp_c = t / 1000.0f;
        fclose(f);
    }
    if ((f = fopen("/proc/rknpu/load", "r"))) {  // "NPU load:  37%"
        if (fgets(line, sizeof(line), f)) {
            const char *p = strchr(line, ':');
            if (p) npu_load_pct = atoi(p + 1);
        }
        fclose(f);
    }
}
