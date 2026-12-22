#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>
#include <string>
#include <thread>
#include <utility>
#include "json.hpp"

struct quality_params { int q; int w; double fps; };

struct quality_ctl {
    static constexpr int N = 8;
    int step = 0;                 // 0 = best
    int bad = 0;
    int64_t good_since = 0;
    int64_t last_change = 0;
    void feed(int64_t now, size_t backlog, int encode_ms, double fps, double cpu_pct);
    quality_params current() const;
};

class Streamer {
public:
    using SendFn = std::function<void(const std::string&)>;
    using BacklogFn = std::function<size_t()>;
    Streamer(SendFn send_bin, BacklogFn backlog, SendFn send_text)
        : send_bin_(std::move(send_bin)), backlog_(std::move(backlog)),
          send_text_(std::move(send_text)) {}
    ~Streamer() { stop(); }
    void start();
    void stop();                              // call before ws.stop()
    void handle(const nlohmann::json& j);     // only after signing in
    void thumb(bool fresh);                   // one picture for the card preview
    void shot(uint64_t n, bool tell);         // one picture in full size, {"type":"shot"}
    void off();                               // also on Close
    std::atomic<bool> disabled{false};        // --no-view
    std::atomic<double> cpu_pct{0.0};

private:
    void loop();
    void send_thumb(bool fresh);
    void send_shots();
    std::mutex shot_mu_; std::vector<std::pair<uint64_t, bool>> shots_;
    std::atomic<int> thumb_{0};               // asked for: 1, 2 = even if unchanged
    uint64_t thumb_hash_ = 0;                 // of the last one sent
    uint16_t thumb_seq_ = 0;
    std::atomic<int64_t> thumb_at_{0};        // when last asked
    SendFn send_bin_, send_text_;
    BacklogFn backlog_;
    std::thread th_;
    std::atomic<bool> running_{false}, on_{false};
    std::atomic<int> fps_max_{2}, q_max_{60}, w_max_{640};
};
