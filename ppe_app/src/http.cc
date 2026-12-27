#include "http.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>

static const int MAX_CONNS = 16;

static bool send_all(int fd, const void *data, size_t len) {
    const char *p = (const char *)data;
    while (len) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n <= 0) return false;
        p += n;
        len -= n;
    }
    return true;
}

static bool send_str(int fd, const std::string &s) { return send_all(fd, s.data(), s.size()); }

static void send_response(int fd, int code, const char *type, const void *body, size_t len) {
    char head[256];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-cache\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : "Not Found", type, len);
    if (send_all(fd, head, n) && len) send_all(fd, body, len);
}

bool HttpServer::start(int port, const std::string &www_dir) {
    www_ = www_dir;
    listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    if (bind(listen_fd_, (sockaddr *)&addr, sizeof(addr)) < 0 || listen(listen_fd_, 8) < 0) {
        printf("[http] không mở được cổng %d\n", port);
        close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    accept_thread_ = std::thread(&HttpServer::accept_loop, this);
    printf("[http] đang nghe cổng %d, www = %s\n", port, www_.c_str());
    return true;
}

void HttpServer::stop() {
    stop_ = true;
    cv_.notify_all();
    if (accept_thread_.joinable()) accept_thread_.join();
    if (listen_fd_ >= 0) close(listen_fd_);
    for (int i = 0; i < 40 && active_conns_ > 0; i++) usleep(50 * 1000);  // chờ các kết nối đang mở kết thúc
}

void HttpServer::set_stats(const std::string &json) {
    std::lock_guard<std::mutex> lk(mu_);
    stats_json_ = json;
}

void HttpServer::push_jpeg(const std::vector<uint8_t> &jpeg) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        jpeg_ = jpeg;
        jpeg_seq_++;
    }
    cv_.notify_all();
}

void HttpServer::accept_loop() {
    while (!stop_) {
        pollfd p = {listen_fd_, POLLIN, 0};
        if (poll(&p, 1, 200) <= 0) continue;
        int fd = accept(listen_fd_, NULL, NULL);
        if (fd < 0) continue;
        if (active_conns_ >= MAX_CONNS) { close(fd); continue; }
        timeval tv = {3, 0};  // client treo không giữ luồng mãi
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        active_conns_++;
        std::thread([this, fd] {
            handle(fd);
            close(fd);
            active_conns_--;
        }).detach();
    }
}

void HttpServer::handle(int fd) {
    char req[2048];
    size_t n = 0;
    while (n < sizeof(req) - 1) {
        ssize_t r = recv(fd, req + n, sizeof(req) - 1 - n, 0);
        if (r <= 0) return;
        n += r;
        req[n] = 0;
        if (strstr(req, "\r\n\r\n")) break;
    }
    char method[8] = {}, path[512] = {};
    if (sscanf(req, "%7s %511s", method, path) != 2 || strcmp(method, "GET")) {
        send_response(fd, 404, "text/plain", "", 0);
        return;
    }
    char *q = strchr(path, '?');
    if (q) *q = 0;

    std::string p = path;
    if (p == "/api/stats") {
        std::string body;
        {
            std::lock_guard<std::mutex> lk(mu_);
            body = stats_json_;
        }
        send_response(fd, 200, "application/json", body.data(), body.size());
    } else if (p == "/stream.mjpg") {
        serve_mjpeg(fd);
    } else if (p == "/snapshot.jpg") {
        std::vector<uint8_t> img;
        {
            std::lock_guard<std::mutex> lk(mu_);
            img = jpeg_;
        }
        send_response(fd, img.empty() ? 404 : 200, "image/jpeg", img.data(), img.size());
    } else {
        serve_file(fd, p == "/" ? "/index.html" : p);
    }
}

void HttpServer::serve_mjpeg(int fd) {
    mjpeg_clients_++;
    if (send_str(fd, "HTTP/1.0 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                     "Cache-Control: no-cache\r\nConnection: close\r\n\r\n")) {
        uint64_t seen = 0;
        std::vector<uint8_t> img;
        while (!stop_) {
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait_for(lk, std::chrono::seconds(1), [&] { return stop_ || jpeg_seq_ != seen; });
                if (stop_) break;
                if (jpeg_seq_ == seen) continue;
                seen = jpeg_seq_;
                img = jpeg_;
            }
            char head[128];
            int n = snprintf(head, sizeof(head), "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n",
                             img.size());
            if (!send_all(fd, head, n) || !send_all(fd, img.data(), img.size()) || !send_str(fd, "\r\n")) break;
        }
    }
    mjpeg_clients_--;
}

static const char *mime(const std::string &p) {
    struct { const char *ext, *type; } table[] = {{".html", "text/html; charset=utf-8"}, {".js", "application/javascript"},
                                                  {".css", "text/css"}, {".png", "image/png"}, {".svg", "image/svg+xml"},
                                                  {".ico", "image/x-icon"}, {".json", "application/json"}};
    for (auto &t : table)
        if (p.size() >= strlen(t.ext) && p.compare(p.size() - strlen(t.ext), std::string::npos, t.ext) == 0)
            return t.type;
    return "application/octet-stream";
}

void HttpServer::serve_file(int fd, const std::string &path) {
    if (path.find("..") != std::string::npos) { send_response(fd, 404, "text/plain", "", 0); return; }
    std::string full = www_ + path;
    FILE *f = fopen(full.c_str(), "rb");
    if (!f) { send_response(fd, 404, "text/plain", "not found", 9); return; }
    std::vector<char> buf;
    char chunk[4096];
    size_t r;
    while ((r = fread(chunk, 1, sizeof(chunk), f)) > 0) buf.insert(buf.end(), chunk, chunk + r);
    fclose(f);
    send_response(fd, 200, mime(path), buf.data(), buf.size());
}
