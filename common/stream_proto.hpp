#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace sp {
// accepted ranges (guide 2.1)
constexpr int FPS_MIN = 1, FPS_MAX = 3;
constexpr int Q_MIN = 25, Q_MAX = 80;
constexpr int W_MIN = 320, W_MAX = 640;          // steps 320/480/640

// frame header (guide 2.2): magic1 + w2 + h2 + seq2, big-endian
constexpr uint8_t MAGIC = 0xA1;                  // protocol version 1
constexpr size_t HDR = 7;

// server limits (guide section 4). These numbers are my choice: tune after measuring.
constexpr size_t MAX_FRAME_BYTES = 200 * 1024;
constexpr int MAX_VIEWERS = 4;
constexpr int MAX_FRAMES_PER_SEC = 4;
constexpr int64_t LEASE_MS = 10000;              // lease ends after 10 s -> stop
constexpr size_t PER_VIEWER_KBPS = 150;          // cap per viewer (5.4)
constexpr size_t TOTAL_KBPS = 400;               // cap in total (5.4)

// card previews: one small picture on request, {"type":"thumb","fresh":bool} from the server.
// the agent answers with an ordinary frame (below), with nothing if the screen is the same as
// in the last one (unless fresh), or with {"type":"thumb_none"} if it cannot be read
constexpr int THUMB_W = 640, THUMB_Q = 55;
constexpr int64_t THUMB_LEASE_MS = 10000;        // asked for until 10 s after the last dashboard
constexpr int THUMB_MANY = 15;                   // up to this many computers every 2 s, else every 5 s
constexpr int THUMB_S = 2, THUMB_MANY_S = 5;
constexpr int64_t THUMB_NOTICE_MS = 60000;       // the student is told again after a pause this long

// quality controller (5.3-5.4)
constexpr size_t BACKLOG_BAD = 100 * 1024;
constexpr double ENC_BAD_RATIO = 0.5;
constexpr double ENC_GOOD_RATIO = 0.25;
constexpr double CPU_GOOD = 50.0;
constexpr int BAD_FRAMES = 3;
constexpr int GOOD_MS = 8000;
constexpr int COOLDOWN_MS = 5000;
constexpr double SKIP_DIFF_PCT = 1.0;
constexpr int KEEPALIVE_MS = 5000;

inline std::string pack(uint16_t w, uint16_t h, uint16_t seq, const std::string& jpg) {
    std::string s;
    s.reserve(HDR + jpg.size());
    s.push_back((char)MAGIC);
    s.push_back((char)(w >> 8));   s.push_back((char)(w & 0xFF));
    s.push_back((char)(h >> 8));   s.push_back((char)(h & 0xFF));
    s.push_back((char)(seq >> 8)); s.push_back((char)(seq & 0xFF));
    s += jpg;
    return s;
}

struct Parsed { uint16_t w = 0, h = 0, seq = 0; };

// checks magic, total size, FF D8, sane w/h. false -> drop the frame
inline bool parse(const std::string& s, Parsed& p) {
    if (s.size() < HDR + 2 || s.size() > HDR + MAX_FRAME_BYTES) return false;
    auto b = [&](size_t i) { return (uint8_t)s[i]; };
    if (b(0) != MAGIC) return false;
    p.w = (uint16_t)((b(1) << 8) | b(2));
    p.h = (uint16_t)((b(3) << 8) | b(4));
    p.seq = (uint16_t)((b(5) << 8) | b(6));
    if (p.w < 16 || p.w > W_MAX || p.h < 16 || p.h > 2000) return false;
    return b(7) == 0xFF && b(8) == 0xD8;
}
} // namespace sp
