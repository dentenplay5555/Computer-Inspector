#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"
#include "stream.hpp"
#include "common/safe.hpp"
#include "screen.hpp"
#include "desk.hpp"
#include "common/stream_proto.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int64_t now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// ladder: lower q first, then w, then fps (guide 5.3)
static const quality_params LADDER[quality_ctl::N] = {
    {60, 640, 2}, {50, 640, 2}, {40, 640, 2}, {30, 640, 2},
    {30, 480, 2}, {30, 320, 2}, {30, 320, 1}, {30, 320, 0.5}};

quality_params quality_ctl::current() const { return LADDER[step]; }

// AIMD + hysteresis + cooldown (guide 5.4)
void quality_ctl::feed(int64_t now, size_t backlog, int enc, double fps, double cpu) {
    double interval = 1000.0 / fps;
    bool is_bad = backlog > sp::BACKLOG_BAD || enc > sp::ENC_BAD_RATIO * interval;
    bool is_good = backlog == 0 && enc < sp::ENC_GOOD_RATIO * interval && cpu < sp::CPU_GOOD;
    bad = is_bad ? bad + 1 : 0;
    if (is_good) { if (!good_since) good_since = now; } else good_since = 0;
    bool cool = (now - last_change) >= sp::COOLDOWN_MS;
    if (cool && bad >= sp::BAD_FRAMES && step < N - 1) {                    // drop fast
        ++step; last_change = now; bad = 0; good_since = 0;
    } else if (cool && good_since && now - good_since >= sp::GOOD_MS && step > 0) {  // rise slowly
        --step; last_change = now; good_since = 0;
    }
}

static void append_cb(void* ctx, void* data, int size) {
    static_cast<std::string*>(ctx)->append((const char*)data, (size_t)size);
}

// integer-scale box filter
static void downscale(const std::vector<uint8_t>& src, int W, int H, int maxw,
                      std::vector<uint8_t>& dst, int& nw, int& nh) {
    int scale = std::max(1, (W + maxw - 1) / maxw);
    nw = W / scale; nh = H / scale;
    dst.resize((size_t)nw * nh * 3);
    for (int y = 0; y < nh; ++y)
        for (int x = 0; x < nw; ++x) {
            int r = 0, g = 0, b = 0;
            for (int dy = 0; dy < scale; ++dy)
                for (int dx = 0; dx < scale; ++dx) {
                    const uint8_t* p = &src[((size_t)(y * scale + dy) * W + (x * scale + dx)) * 3];
                    r += p[0]; g += p[1]; b += p[2];
                }
            int n = scale * scale;
            uint8_t* o = &dst[((size_t)y * nw + x) * 3];
            o[0] = (uint8_t)(r / n); o[1] = (uint8_t)(g / n); o[2] = (uint8_t)(b / n);
        }
}

// 64x36 grey thumbnail to compare with the previous frame (5.3 step 4)
static void thumb(const std::vector<uint8_t>& img, int w, int h, std::vector<uint8_t>& t) {
    t.resize(64 * 36);
    for (int y = 0; y < 36; ++y)
        for (int x = 0; x < 64; ++x) {
            const uint8_t* p = &img[((size_t)(y * h / 36) * w + (x * w / 64)) * 3];
            t[y * 64 + x] = (uint8_t)((p[0] * 30 + p[1] * 59 + p[2] * 11) / 100);
        }
}
static double diff_pct(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.size() != b.size() || a.empty()) return 100.0;
    long sum = 0;
    for (size_t i = 0; i < a.size(); ++i) sum += std::abs((int)a[i] - (int)b[i]);
    return (double)sum / a.size() / 255.0 * 100.0;
}

void Streamer::start() {
    if (running_.exchange(true)) return;
    th_ = std::thread([this] { while (running_) if (!safe("Showing the screen", [this] { loop(); })) sleep_ms(1000); });
}
void Streamer::stop() {
    running_ = false;
    if (th_.joinable()) th_.join();
}
void Streamer::off() {
    if (on_.exchange(false)) std::fprintf(stderr, "[stream] teacher stopped viewing\n");
}

// check the type of every field, then clamp (guide 2.1). No exception may leave the callback
void Streamer::handle(const nlohmann::json& j) {
    try {
        if (!j.is_object() || !j.contains("on") || !j["on"].is_boolean()) return;
        if (!j["on"].get<bool>()) { off(); return; }
        if (disabled) {
            send_text_(R"({"type":"stream_ack","ok":false,"reason":"no-view"})");
            return;
        }
        auto geti = [&](const char* k, int lo, int hi, int def) {
            if (j.contains(k) && j[k].is_number_integer())
                return std::clamp(j[k].get<int>(), lo, hi);
            return def;
        };
        fps_max_ = geti("fps", sp::FPS_MIN, sp::FPS_MAX, 2);
        q_max_ = geti("q", sp::Q_MIN, sp::Q_MAX, 60);
        int w = geti("w", sp::W_MIN, sp::W_MAX, 640);
        w_max_ = (w < 400) ? 320 : (w < 560) ? 480 : 640;
        if (!on_.exchange(true)) {
            std::fprintf(stderr, "[stream] *** teacher is viewing this screen ***\n");
            desk_notify("Computer Inspector", "คุณครูกำลังรับชมหน้าจอนี้ / Your teacher is viewing this screen");
        }
    } catch (...) {}
}

void Streamer::thumb(bool fresh) {
    if (disabled) {
        send_text_(R"({"type":"stream_ack","ok":false,"reason":"no-view"})");
        return;
    }
    int64_t t = now_ms(), last = thumb_at_.exchange(t);
    if (!last || t - last > sp::THUMB_NOTICE_MS) {
        std::fprintf(stderr, "[stream] *** the teacher's dashboard shows a small preview of this screen ***\n");
        desk_notify("Computer Inspector", "คุณครูสามารถดูภาพย่อของหน้าจอนี้ได้ / Your teacher can see a small preview of this screen");
    }
    thumb_ = fresh ? 2 : 1;
}

void Streamer::shot(uint64_t n, bool tell) {
    std::lock_guard<std::mutex> l(shot_mu_);
    if (shots_.size() < 4) shots_.push_back({n, tell});
}
void Streamer::send_shots() {
    std::vector<std::pair<uint64_t, bool>> v;
    { std::lock_guard<std::mutex> l(shot_mu_); v.swap(shots_); }
    for (auto& [n, tell] : v) {
        std::string why, jpg;
        std::vector<uint8_t> rgb;
        int W = 0, H = 0;
        try {
            if (disabled) why = "no-view";
            else if (!grab(rgb, W, H)) why = "no picture";
            else for (int q : {88, 70, 50}) {            // several large monitors are one picture
                jpg.clear();
                stbi_write_jpg_to_func(append_cb, &jpg, W, H, 3, rgb.data(), q);
                if (jpg.size() < 7u * 1024 * 1024) break;
            }
            if (why.empty() && (jpg.empty() || jpg.size() > 7u * 1024 * 1024)) why = "too large";
        } catch (const std::exception&) { why = "no memory"; }
        if (!why.empty()) { send_text_(nlohmann::json{{"type", "shot_no"}, {"n", n}, {"why", why}}.dump()); continue; }
        std::string s = "P";
        for (int i = 7; i >= 0; i--) s += (char)(n >> (8 * i) & 0xff);
        send_bin_(s + jpg);
        std::fprintf(stderr, "[stream] *** a teacher took a screenshot ***\n");
        if (tell) desk_notify("Computer Inspector", "คุณครูบันทึกภาพหน้าจอนี้แล้ว / Your teacher has taken a screenshot of this screen");
    }
}
void Streamer::send_thumb(bool fresh) {
    std::vector<uint8_t> rgb, small;
    int W = 0, H = 0, nw, nh;
    if (!grab(rgb, W, H)) {
        thumb_hash_ = 0;
        send_text_(R"({"type":"thumb_none"})");
        return;
    }
    downscale(rgb, W, H, sp::THUMB_W, small, nw, nh);
    uint64_t h = 1469598103934665603ull;                       // fnv-1a
    for (uint8_t b : small) h = (h ^ b) * 1099511628211ull;
    if (h == thumb_hash_ && !fresh) return;
    std::string jpg;
    stbi_write_jpg_to_func(append_cb, &jpg, nw, nh, 3, small.data(), sp::THUMB_Q);
    send_bin_(sp::pack((uint16_t)nw, (uint16_t)nh, thumb_seq_++, jpg));
    thumb_hash_ = h;
}

void Streamer::loop() {
    std::vector<uint8_t> rgb, small, th, prev_th;
    quality_ctl ctl;
    uint16_t seq = 0;
    int64_t last_sent = 0;
    bool was_on = false;

    while (running_) {
        send_shots();
        if (!on_) {
            if (was_on) { ctl = quality_ctl(); prev_th.clear(); was_on = false; }
            if (int th = thumb_.exchange(0)) send_thumb(th == 2);
            sleep_ms(200);                       // idle when nobody watches
            continue;
        }
        was_on = true;
        int64_t t0 = now_ms();
        int W = 0, H = 0;
        if (!grab(rgb, W, H)) { sleep_ms(500); continue; }

        quality_params p = ctl.current();
        double fps = std::min(p.fps, (double)fps_max_.load());
        int q = std::min(p.q, q_max_.load());
        int wmax = std::min(p.w, w_max_.load());

        int nw, nh;
        downscale(rgb, W, H, wmax, small, nw, nh);
        ::thumb(small, nw, nh, th);
        bool similar = diff_pct(th, prev_th) < sp::SKIP_DIFF_PCT;
        bool keepalive = (t0 - last_sent) >= sp::KEEPALIVE_MS;
        size_t backlog = backlog_();

        int enc_ms = 0;
        bool skip = (similar && !keepalive) || backlog > 2 * sp::BACKLOG_BAD;
        if (!skip) {
            std::string jpg;
            int64_t e0 = now_ms();
            stbi_write_jpg_to_func(append_cb, &jpg, nw, nh, 3, small.data(), q);
            enc_ms = (int)(now_ms() - e0);
            send_bin_(sp::pack((uint16_t)nw, (uint16_t)nh, seq++, jpg));
            prev_th = th;
            last_sent = t0;
        }
        ctl.feed(now_ms(), backlog, enc_ms, fps, cpu_pct.load());

        int wait = (int)(1000.0 / fps) - (int)(now_ms() - t0);
        sleep_ms(std::max(10, wait));            // keep the set fps
    }
}
