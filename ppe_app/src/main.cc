// ppe_app: giám sát PPE trên Luckfox Pico Max (RV1106)
// camera -> NPU (YOLO26n INT8) -> luật vi phạm + debounce -> loa/LED -> vẽ box -> RTSP + MJPEG + dashboard HTTP
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "alarm.h"
#include "camera.h"
#include "common.h"
#include "detector.h"
#include "http.h"
#include "renderer.h"
#include "report.h"
#include "rules.h"
#include "stats.h"
#include "tracker.h"
#include "voice.h"

static volatile sig_atomic_t g_run = 1;
static void on_signal(int) { g_run = 0; }

struct Options {
    std::string model = "./model/ppe.rknn", www = "./www", csv;
    int port = 8080, jpeg_quality = 70;
    float conf = 0.35f, dedup_iou = 0.6f;
    bool gpio = false, rtsp = true, full_cleanup = false, cpu_pre = false, serial = false, voice = false;
    std::string voice_dev = "/dev/ttyS1";
    int voice_volume = 20;
    int hi_w = 0, hi_h = 0;                 // --hires WxH: kênh camera độ phân giải cao
    // Vạch ảo: --line bật theo dõi qua vạch, --report gửi ảnh người phớt lờ cảnh báo về server nội bộ
    bool line_on = false, line_flip = false;
    int line[4] = {256, 0, 256, 288};
    float warn_grace_s = 2;
    bool report_test = false;               // chỉ để kiểm tra: mỗi 5 s tự tạo một lượt qua vạch giả từ giữa khung
    std::string report_host = "", device = "gate-1";
    int report_port = 5000;
    int min_person_h = 80, min_head_h = 7;
    float idle_fps = 4, idle_after_s = 3;  // chế độ chờ: idle_fps = 0 thì tắt
    int stress_boxes = 0;                   // chỉ để đo: vẽ thêm N box giả (cảnh đông người), không ảnh hưởng luật/cảnh báo
};

// Chế độ chờ: không thấy gì trong idle_after_s giây thì NPU chỉ chạy idle_fps khung/giây
struct IdleState {
    bool idle = false;
    int wakeups = 0;            // số lần chờ -> giám sát
    long skipped = 0;           // khung camera bỏ qua (trả lại ngay, không qua NPU)
    double idle_ms = 0;         // tổng thời gian ở chế độ chờ
    double mode_start = 0;      // lúc vào chế độ hiện tại
};

static void usage(const char *prog) {
    printf("Usage: %s [--model F] [--www DIR] [--port N] [--conf X] [--gpio] [--no-rtsp] [--csv F]\n"
           "          [--min-person-h PX] [--min-head-px PX] [--jpeg-quality Q] [--no-dedup] [--full-cleanup] [--cpu-preprocess]\n"
           "          [--idle-fps N (0 = tắt chế độ chờ)] [--idle-after S] [--serial] [--stress-boxes N]\n"
           "          [--voice] [--voice-dev DEV] [--voice-volume 0-30] [--hires WxH]\n"
           "          [--line X1,Y1,X2,Y2] [--line-flip] [--warn-grace S] [--report HOST:PORT] [--device NAME]\n", prog);
}

static Options parse(int argc, char **argv) {
    Options o;
    static option longopts[] = {{"model", 1, 0, 'm'}, {"www", 1, 0, 'w'},      {"port", 1, 0, 'p'},
                                {"conf", 1, 0, 'c'},  {"gpio", 0, 0, 'g'},     {"no-rtsp", 0, 0, 'r'},
                                {"csv", 1, 0, 'l'},   {"min-person-h", 1, 0, 'h'}, {"min-head-px", 1, 0, 'E'}, {"jpeg-quality", 1, 0, 'q'},
                                {"no-dedup", 0, 0, 'd'}, {"full-cleanup", 0, 0, 'f'}, {"cpu-preprocess", 0, 0, 'u'}, {"help", 0, 0, '?'},
                                {"idle-fps", 1, 0, 'i'}, {"idle-after", 1, 0, 'a'}, {"serial", 0, 0, 's'},
                                {"stress-boxes", 1, 0, 'b'}, {"voice", 0, 0, 'v'}, {"voice-dev", 1, 0, 'D'},
                                {"voice-volume", 1, 0, 'V'}, {"hires", 1, 0, 'H'}, {"line", 1, 0, 'L'},
                                {"line-flip", 0, 0, 'F'}, {"warn-grace", 1, 0, 'G'}, {"report", 1, 0, 'R'},
                                {"device", 1, 0, 'I'}, {"report-test", 0, 0, 'T'}, {0, 0, 0, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "", longopts, NULL)) != -1) {
        switch (c) {
            case 'm': o.model = optarg; break;
            case 'w': o.www = optarg; break;
            case 'p': o.port = atoi(optarg); break;
            case 'c': o.conf = atof(optarg); break;
            case 'g': o.gpio = true; break;
            case 'r': o.rtsp = false; break;
            case 'l': o.csv = optarg; break;
            case 'h': o.min_person_h = atoi(optarg); break;
            case 'E': o.min_head_h = atoi(optarg); break;
            case 'q': o.jpeg_quality = atoi(optarg); break;
            case 'd': o.dedup_iou = 0; break;
            case 'f': o.full_cleanup = true; break;
            case 'u': o.cpu_pre = true; break;
            case 'i': o.idle_fps = atof(optarg); break;
            case 'a': o.idle_after_s = atof(optarg); break;
            case 's': o.serial = true; break;
            case 'b': o.stress_boxes = atoi(optarg); break;
            case 'v': o.voice = true; break;
            case 'D': o.voice_dev = optarg; break;
            case 'V': o.voice_volume = atoi(optarg); break;
            case 'H': sscanf(optarg, "%dx%d", &o.hi_w, &o.hi_h); break;
            case 'L':
                o.line_on = true;
                sscanf(optarg, "%d,%d,%d,%d", &o.line[0], &o.line[1], &o.line[2], &o.line[3]);
                break;
            case 'F': o.line_flip = true; break;
            case 'G': o.warn_grace_s = atof(optarg); break;
            case 'R': {
                o.line_on = true;
                std::string s = optarg;
                size_t c = s.find(':');
                o.report_host = s.substr(0, c);
                if (c != std::string::npos) o.report_port = atoi(s.c_str() + c + 1);
                if (o.hi_w == 0) { o.hi_w = 1920; o.hi_h = 1080; }  // ảnh bằng chứng lấy từ kênh cao
                break;
            }
            case 'I': o.device = optarg; break;
            case 'T': o.report_test = true; break;
            default: usage(argv[0]); exit(1);
        }
    }
    return o;
}

static std::string build_json(const Options &o, bool rga, const Detector &det, const StageTimes &st, const SysMonitor &sys,
                              const Renderer::Stats &rs, bool threaded, float fps, const Verdict &v, const Rules &rules, const Alarm &alarm, const Voice &voice,
                              const LineTracker &tracker, const Reporter::Stats &ev, double crop_ms, const IdleState &is,
                              int mjpeg_clients, double hi_lag_ms, double t_ms, double start_ms, long frames) {
    char buf[512];
    std::string j = "{";
    snprintf(buf, sizeof(buf),
             "\"uptime_s\":%.1f,\"frames\":%ld,\"fps\":%.2f,\"model\":\"%s\",\"input\":\"%dx%d\",\"conf\":%.2f,"
             "\"preprocess\":\"%s\",",
             (t_ms - start_ms) / 1000, frames, fps, o.model.c_str(), det.width(), det.height(), o.conf, rga ? "rga" : "cpu");
    j += buf;
    snprintf(buf, sizeof(buf),
             "\"mode\":\"%s\",\"idle_fps\":%.1f,\"idle_after_s\":%.1f,\"idle_pct\":%.1f,\"mode_s\":%.1f,\"wakeups\":%d,"
             "\"frames_skipped\":%ld,\"mjpeg_clients\":%d,\"hi_lag_ms\":%.1f,",
             is.idle ? "idle" : "active", o.idle_fps, o.idle_after_s,
             100.0 * (is.idle_ms + (is.idle ? t_ms - is.mode_start : 0)) / (t_ms - start_ms + 1e-3),
             (t_ms - is.mode_start) / 1000, is.wakeups, is.skipped, mjpeg_clients, hi_lag_ms);
    j += buf;
    snprintf(buf, sizeof(buf), "\"pipeline\":\"%s\",\"video_fps\":%.2f,\"video_dropped\":%ld,",
             threaded ? "parallel" : "serial", rs.video_fps, rs.dropped);
    j += buf;
    j += "\"lat_ms\":{";
    for (int s = 0; s < NUM_STAGES; s++) {
        snprintf(buf, sizeof(buf), "%s\"%s\":%.2f", s ? "," : "", STAGE_NAMES[s], st.ms[s]);
        j += buf;
    }
    snprintf(buf, sizeof(buf),
             "},\"cpu_pct\":%.1f,\"app_cpu_pct\":%.1f,\"app_rss_mb\":%.1f,\"mem_avail_mb\":%.1f,\"mem_total_mb\":%.1f,"
             "\"npu_load_pct\":%d,\"temp_c\":%.1f,",
             sys.cpu_pct, sys.app_cpu_pct, sys.app_rss_mb, sys.mem_avail_mb, sys.mem_total_mb, sys.npu_load_pct,
             sys.temp_c);
    j += buf;
    snprintf(buf, sizeof(buf), "\"detections\":{\"person\":%d,\"helmet\":%d,\"no_helmet\":%d,\"vest\":%d},",
             v.counts[CLS_PERSON], v.counts[CLS_HELMET], v.counts[CLS_NO_HELMET], v.counts[CLS_VEST]);
    j += buf;
    snprintf(buf, sizeof(buf),
             "\"violation\":{\"no_helmet\":%s,\"no_vest\":%s,\"alarm\":%s,\"muted\":%s,\"gpio\":%s,"
             "\"voice\":%s,\"voice_track\":%d,\"voice_plays\":%d},\"events_total\":%d,",
             v.no_helmet ? "true" : "false", v.no_vest ? "true" : "false", rules.alarm() ? "true" : "false",
             alarm.muted(t_ms) ? "true" : "false",
             alarm.enabled() ? "true" : "false", voice.enabled() ? "true" : "false", voice.last_track(), voice.plays(),
             rules.events_total);
    j += buf;
    snprintf(buf, sizeof(buf),
             "\"evidence\":{\"line\":%s,\"report\":%s,\"tracks\":%d,\"crossed\":%ld,\"captured\":%ld,\"sent\":%ld,"
             "\"queued\":%d,\"dropped\":%ld,\"online\":%s,\"last_kb\":%.1f,\"crop_ms\":%.1f},\"events\":[",
             o.line_on ? "true" : "false", o.report_host.empty() ? "false" : "true", tracker.active(), tracker.crossed,
             ev.captured, ev.sent, ev.queued, ev.dropped, ev.online ? "true" : "false", ev.last_kb, crop_ms);
    j += buf;
    for (size_t i = 0; i < rules.events.size(); i++) {
        const Event &e = rules.events[i];
        snprintf(buf, sizeof(buf), "%s{\"start_s\":%.1f,\"dur_s\":%.1f,\"no_helmet\":%s,\"no_vest\":%s,\"open\":%s}",
                 i ? "," : "", e.start_s, e.dur_s, e.no_helmet ? "true" : "false", e.no_vest ? "true" : "false",
                 e.open ? "true" : "false");
        j += buf;
    }
    j += "]}";
    return j;
}

// Cảnh đông người giả lập để đo chi phí vẽ: n box xếp lưới, đủ 4 lớp, một nửa số người bị đánh dấu thiếu áo
static void add_stress_boxes(int n, int w, int h, std::vector<Det> &dets, Verdict &v) {
    int cols = 1;
    while (cols * cols < n) cols++;
    int rows = (n + cols - 1) / cols, cw = w / cols, ch = h / rows;
    for (int i = 0; i < n; i++) {
        int x = (i % cols) * cw, y = (i / cols) * ch, cls = i % NUM_CLS;
        if (cls == CLS_PERSON && (i / NUM_CLS) % 2 == 0) v.bad_persons.push_back((int)dets.size());
        dets.push_back({cls, 0.5f + 0.01f * (i % 50), x + 4, y + 18, x + cw - 4, y + ch - 4});
    }
}

int main(int argc, char **argv) {
    Options opt = parse(argc, argv);
    setvbuf(stdout, NULL, _IONBF, 0);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    system("RkLunch-stop.sh >/dev/null 2>&1");  // rkipc đang giữ camera thì phải dừng trước

    Detector det;
    Camera cam;
    Alarm alarm;
    Voice voice;
    LineTracker tracker;
    Reporter reporter;
    HttpServer http;
    Renderer rend;
    Rules rules;
    rules.min_person_h = opt.min_person_h;
    rules.min_head_h = opt.min_head_h;
    int ret = 1;
    bool rga = false;
    FILE *csv = nullptr;

    if (!det.init(opt.model.c_str(), !opt.cpu_pre)) goto cleanup;
    rules.frame_w = det.width();
    printf("[rules] thiếu mũ: đầu cao >= %d px, %d/%d khung | thiếu áo: người cao >= %d px, không chạm mép, %d/%d khung\n",
           rules.min_head_h, rules.db.helmet_on, rules.db.helmet_win, rules.min_person_h, rules.db.vest_on, rules.db.vest_win);
    if (!cam.init(det.width(), det.height(), opt.rtsp, opt.jpeg_quality, opt.hi_w, opt.hi_h)) goto cleanup;
    rga = !opt.cpu_pre && cam.use_rga(det.input_fd(), det.input_size(), det.stride() / 3);
    if (!rga) printf("[app] tiền xử lý: CPU (OpenCV)\n");
    if (!alarm.init(opt.gpio)) printf("[gpio] lỗi khởi tạo, chạy tiếp không có LED/nút\n");
    voice.volume = opt.voice_volume;
    if (!voice.init(opt.voice, opt.voice_dev.c_str())) printf("[voice] lỗi khởi tạo, chạy tiếp không có giọng nói\n");
    if (!http.start(opt.port, opt.www)) goto cleanup;
    rend.start(&cam, &http, !opt.serial);
    if (opt.line_on) {
        tracker.x1 = opt.line[0]; tracker.y1 = opt.line[1];
        tracker.x2 = opt.line[2]; tracker.y2 = opt.line[3];
        tracker.flip = opt.line_flip;
        tracker.db = rules.db;
        tracker.grace_ms = opt.warn_grace_s * 1000;
        printf("[line] vạch (%d,%d)-(%d,%d), phớt lờ = đã cảnh báo >= %.1f s\n", tracker.x1, tracker.y1, tracker.x2,
               tracker.y2, opt.warn_grace_s);
    }
    if (!opt.report_host.empty()) reporter.start(&cam, opt.report_host, opt.report_port, opt.device);
    if (opt.stress_boxes > 0) printf("[app] ĐO: vẽ thêm %d box giả mỗi khung\n", opt.stress_boxes);
    if (!opt.csv.empty() && (csv = fopen(opt.csv.c_str(), "w")))
        fprintf(csv, "t_s,fps,npu_ms,total_ms,cpu_pct,app_cpu_pct,app_rss_mb,mem_avail_mb,temp_c,npu_load_pct,alarm,"
                     "events_total,idle\n");
    if (opt.idle_fps > 0)
        printf("[app] chế độ chờ: sau %.1f s không thấy đối tượng nào, NPU chạy %.1f khung/giây\n", opt.idle_after_s,
               opt.idle_fps);

    {
        // Camera đặt giữa khung input theo chiều dọc; phần pad giữ màu 114 như lúc train
        cv::Mat npu_cam(cam.cam_h(), cam.cam_w(), CV_8UC3, det.input() + cam.pad_top() * det.stride(), det.stride());
        cv::Mat npu_full(det.height(), det.width(), CV_8UC3, det.input(), det.stride());
        std::vector<Det> dets;
        std::vector<Crossing> crossings;
        double t_crossed = -1e9, t_test = 0;
        bool was_on = false;
        RenderJob job;
        cv::Mat check;
        int rga_fail = 0;
        StageTimes st;
        SysMonitor sys;
        Verdict v;
        float fps = 0;
        long frames = 0;
        const double start = now_ms();
        double t_prev = start, t_sys = 0, t_json = 0;
        IdleState is;
        is.mode_start = start;
        // Khoảng cách giữa hai khung xử lý ở chế độ chờ. Trừ nửa chu kỳ camera (~17 ms) để khung kế tiếp
        // đến đúng hạn được nhận luôn, không phải chờ thêm nguyên một khung.
        const double idle_period = opt.idle_fps > 0 ? 1000.0 / opt.idle_fps - 17 : 0;
        double t_seen = start, t_proc = 0;  // lần cuối thấy đối tượng / lần cuối xử lý một khung
        printf("[app] đang chạy. Dashboard: http://<board>:%d  (laptop: adb forward tcp:%d tcp:%d)\n", opt.port,
               opt.port, opt.port);

        while (g_run) {
            // Chế độ chờ: chưa tới lượt thì trả khung lại cho camera ngay (không RGA/NPU/vẽ/mã hóa).
            // GetChnFrame chặn tới khi có khung mới nên vòng lặp không quay rỗng, và khung được xử lý luôn là khung mới nhất.
            if (is.idle && now_ms() - t_proc < idle_period) {
                if (cam.skip(1000)) is.skipped++;
                continue;
            }
            double t0 = now_ms();
            t_proc = t0;
            int buf = rend.acquire();  // khung hiển thị trống (luồng hiển thị có thể còn đang vẽ khung trước)
            if (rga) {
                if (!cam.grab_rga(1000, buf, frames == 0 ? &check : nullptr)) {
                    if (++rga_fail >= 5) { rga = false; printf("[rga] lỗi liên tiếp, chuyển sang CPU\n"); }
                    continue;
                }
                rga_fail = 0;
                if (frames == 0) {  // khung đầu: so ảnh RGA (input NPU) với OpenCV để chắc màu đầu vào không lệch
                    // buffer input không cache: CPU đọc thẳng được
                    cv::Mat diff;
                    cv::absdiff(npu_cam, check, diff);
                    double mx;
                    cv::minMaxLoc(diff.reshape(1), NULL, &mx);
                    printf("[rga] so với OpenCV: lệch trung bình %.2f, lớn nhất %.0f (thang 0-255)\n",
                           cv::mean(diff.reshape(1))[0], mx);
                }
            } else if (!cam.grab(npu_cam, 1000)) {
                continue;
            }
            cam.grab_hires();
            double t1 = now_ms();
            if (!rga) npu_full.copyTo(cam.display(buf));  // khung hiển thị = ảnh model thấy (cùng RGB, cùng pad)
            double t2 = now_ms();

            det.run(opt.conf, opt.dedup_iou, dets);
            double t3 = now_ms();
            v = rules.evaluate(dets);
            // 2 s đầu camera còn tự cân bằng sáng, khung tối/nhòe dễ báo nhầm -> chưa xét vi phạm
            bool on = rules.update(t3 - start < 2000 ? Verdict() : v, t3, start);
            if (on && !was_on) {  // ghi lại box lúc cảnh báo bật, để dò báo nhầm
                printf("[alarm] %.1f s:", (t3 - start) / 1000);
                for (const Det &d : dets)
                    printf(" %s %.2f (%d,%d %dx%d)", CLASS_NAMES[d.cls], d.score, d.x1, d.y1, d.x2 - d.x1, d.y2 - d.y1);
                printf("\n");
            }
            was_on = on;
            alarm.update(on);
            // Câu nói theo loại vi phạm của cả sự kiện (cộng dồn các khung), ổn định hơn khung hiện tại
            if (on && !rules.events.empty())
                voice.update(on, rules.events.front().no_helmet, rules.events.front().no_vest, alarm.muted(t3), t3);
            else
                voice.update(on, v.no_helmet, v.no_vest, alarm.muted(t3), t3);
            if (opt.line_on) {
                tracker.update(dets, v, on, t3, crossings);
                if (opt.report_test && t3 - t_test > 5000 && t3 - start > 5000) {
                    t_test = t3;
                    crossings.push_back({{CLS_PERSON, 0.5f, 216, 44, 296, 244}, 0, true, false});
                }
                for (const Crossing &c : crossings) {
                    printf("[line] %.1f s: người #%d qua vạch dù đã cảnh báo (mũ %d, áo %d)\n", (t3 - start) / 1000, c.id,
                           c.no_helmet, c.no_vest);
                    t_crossed = t3;
                    if (!reporter.enabled()) continue;
                    int ev = cam.ev_capture(c.box);
                    if (ev >= 0) reporter.submit({ev, c.id, c.no_helmet, c.no_vest, c.box.score, t3});
                }
            }
            // Thấy bất kỳ lớp nào (người, đầu, mũ, áo) hoặc còn đang cảnh báo -> giám sát toàn tốc độ
            if (!dets.empty() || on) t_seen = t3;
            bool want_idle = opt.idle_fps > 0 && t3 - t_seen >= opt.idle_after_s * 1000;
            if (want_idle != is.idle) {
                if (is.idle) {
                    is.idle_ms += t3 - is.mode_start;
                    is.wakeups++;
                }
                is.idle = want_idle;
                is.mode_start = t3;
                printf("[app] %.1f s: %s\n", (t3 - start) / 1000,
                       is.idle ? "không có ai -> chế độ CHỜ" : "phát hiện đối tượng -> chế độ GIÁM SÁT");
            }
            double t4 = now_ms();

            // Vẽ + mã hóa: --serial thì làm ngay tại đây, mặc định giao cho luồng hiển thị và đi tiếp
            job.buf = buf;
            job.dets = dets;
            job.v = v;
            if (opt.stress_boxes > 0) add_stress_boxes(opt.stress_boxes, det.width(), det.height(), job.dets, job.v);
            job.alarm = on;
            job.idle = is.idle;
            job.fps = fps;
            job.npu_ms = det.npu_ms;
            job.line_on = opt.line_on;
            memcpy(job.line, opt.line, sizeof(job.line));
            job.line_flip = opt.line_flip;
            job.crossed = t4 - t_crossed < 1500;
            rend.submit(job);
            double t6 = now_ms();
            Renderer::Stats rs = rend.stats();

            st.add(ST_WAIT, t1 - t0 - cam.cvt_ms);
            st.add(ST_PRE, cam.cvt_ms + (t2 - t1));
            st.add(ST_NPU, det.npu_ms);
            st.add(ST_POST, det.post_ms + (t4 - t3));
            st.ms[ST_DRAW] = rs.draw_ms;
            st.ms[ST_ENC] = rs.enc_ms;
            // Thời gian luồng AI giữ một khung, không tính chờ camera. Chạy song song thì không gồm vẽ + mã hóa.
            st.add(ST_TOTAL, t6 - t1 + cam.cvt_ms);
            float inst = 1000.0f / (float)(t6 - t_prev);
            fps = fps == 0 ? inst : 0.9f * fps + 0.1f * inst;
            t_prev = t6;
            frames++;

            if (t6 - t_sys >= 1000) {
                sys.sample();
                t_sys = t6;
                if (csv) {
                    fprintf(csv, "%.1f,%.2f,%.2f,%.2f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,%d,%d,%d\n", (t6 - start) / 1000, fps,
                            st.ms[ST_NPU], st.ms[ST_TOTAL], sys.cpu_pct, sys.app_cpu_pct, sys.app_rss_mb,
                            sys.mem_avail_mb, sys.temp_c, sys.npu_load_pct, on, rules.events_total, is.idle);
                    fflush(csv);
                }
                if (frames % 150 < 30)  // khoảng 5 giây in một lần
                    printf("[app] %.1f FPS (video %.1f) | npu %.1f ms | total %.1f ms | draw %.1f ms | cpu %.0f%% | "
                           "alarm %d | events %d | %s\n", fps, rs.video_fps, st.ms[ST_NPU], st.ms[ST_TOTAL], rs.draw_ms,
                           sys.cpu_pct, on, rules.events_total, is.idle ? "chờ" : "giám sát");
            }
            if (t6 - t_json >= 250) {
                http.set_stats(build_json(opt, rga, det, st, sys, rs, rend.threaded(), fps, v, rules, alarm, voice, tracker,
                                          reporter.stats(), cam.ev_crop_ms, is, http.mjpeg_clients(), cam.hi_lag_ms, t6, start,
                                          frames));
                t_json = t6;
            }
        }
        ret = 0;
    }

cleanup:
    printf("[app] dừng...\n");
    alarm.release();  // LED tắt trước tiên
    voice.release();
    if (csv) fclose(csv);
    if (!opt.full_cleanup) {
        // Giải phóng VI/VENC/ISP khi thoát từng làm board treo -> để kernel tự thu hồi khi tiến trình kết thúc
        printf("[app] thoát nhanh (dùng --full-cleanup để giải phóng camera/encoder tường minh)\n");
        _exit(ret);
    }
    reporter.stop();
    rend.stop();
    http.stop();
    cam.release();
    det.release();
    printf("[app] đã thoát\n");
    return ret;
}
