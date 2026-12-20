#include "ctl.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#ifndef _WIN32
#include <sys/stat.h>
#endif
using json = nlohmann::json;

namespace ctl {

static int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}

const char* why_str(Why w) {
  switch (w) {
    case Why::ok:             return "";
    case Why::denied_policy:  return "denied_policy";
    case Why::bad_args:       return "bad_args";
    case Why::expired:        return "expired";
    case Why::unsupported_os: return "unsupported_os";
    case Why::failed:         return "failed";
    case Why::busy:           return "busy";
  }
  return "failed";
}

// the allowlist written into the code (guide 4.2 step 4). Add shutdown / close_app / cancel later.
bool is_known_act(const std::string& a) { return a == "msg" || a == "lock"; }

static bool valid_cid(const std::string& s) {
  if (s.empty() || s.size() > MAX_CID_LEN) return false;
  for (unsigned char c : s)
    if (!(std::isalnum(c) || c == '-')) return false;
  return true;
}

// integer only (a float or a string is refused); unsigned values that are too big are refused too
static bool get_int(const json& v, long long& out) {
  if (!v.is_number_integer()) return false;
  if (v.is_number_unsigned()) {
    unsigned long long u = v.get<unsigned long long>();
    if (u > (1ULL << 40)) return false;
    out = (long long)u;
    return true;
  }
  out = v.get<long long>();
  return true;
}

bool clean_text(const std::string& in, std::string& out) {
  out.clear();
  if (in.empty() || in.size() > MAX_TEXT_BYTES) return false;
  static const uint32_t minv[5] = {0, 0, 0x80, 0x800, 0x10000};   // smallest value per length
  size_t i = 0, ncp = 0;
  while (i < in.size()) {
    unsigned char b = (unsigned char)in[i];
    uint32_t cp;
    size_t len;
    if (b < 0x80)               { cp = b;        len = 1; }
    else if ((b & 0xE0) == 0xC0) { cp = b & 0x1F; len = 2; }
    else if ((b & 0xF0) == 0xE0) { cp = b & 0x0F; len = 3; }
    else if ((b & 0xF8) == 0xF0) { cp = b & 0x07; len = 4; }
    else return false;
    if (i + len > in.size()) return false;
    for (size_t k = 1; k < len; k++) {
      unsigned char c = (unsigned char)in[i + k];
      if ((c & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (c & 0x3F);
    }
    if (len > 1 && cp < minv[len]) return false;                    // overlong form
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    if (++ncp > MAX_TEXT_CP) return false;
    bool drop = false, space = false;
    if (cp == '\n' || cp == '\t' || cp == '\r') space = true;
    else if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) drop = true;       // control chars, ESC, NUL
    else if (cp == 0x2028 || cp == 0x2029 || cp == 0x200E || cp == 0x200F || cp == 0xFEFF ||
             (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069)) drop = true;  // line separators, bidi tricks
    if (drop) { i += len; continue; }
    if (space) out += ' ';
    else out.append(in, i, len);
    i += len;
  }
  size_t a = out.find_first_not_of(' ');
  if (a == std::string::npos) { out.clear(); return false; }
  size_t z = out.find_last_not_of(' ');
  out = out.substr(a, z - a + 1);
  return true;
}

bool load_policy(const std::string& path, Policy& out, std::string& err) {
  out = Policy();
  err.clear();
#ifndef _WIN32
  struct stat st;
  if (::stat(path.c_str(), &st) != 0) { err = "agent.policy not found"; return false; }
  // only the room admin may edit this file (guide 4.1): refuse it if group/others can write
  if (st.st_mode & (S_IWGRP | S_IWOTH)) { err = "agent.policy is writable by group/others, refused"; return false; }
#endif
  std::ifstream f(path, std::ios::binary);
  if (!f) { err = "agent.policy not found"; return false; }
  std::stringstream ss;
  ss << f.rdbuf();
  std::string txt = ss.str();
  if (txt.size() > 64 * 1024) { err = "agent.policy too large"; return false; }
  json j = json::parse(txt, nullptr, false);
  if (j.is_discarded() || !j.is_object()) { err = "agent.policy is not a JSON object"; return false; }
  if (j.contains("allow") && j["allow"].is_array())
    for (auto& a : j["allow"])
      if (a.is_string() && is_known_act(a.get<std::string>())) out.allow.insert(a.get<std::string>());
  if (j.contains("close_allow") && j["close_allow"].is_array())
    for (auto& a : j["close_allow"]) {
      if (!a.is_string()) continue;
      std::string s = a.get<std::string>();
      bool ok = !s.empty() && s.size() <= 100;
      for (unsigned char c : s) if (c < 0x20 || c == 0x7F || c == '/' || c == '\\') ok = false;
      if (ok) out.close_allow.insert(s);
    }
  long long d;
  if (j.contains("shutdown_min_delay_s") && get_int(j["shutdown_min_delay_s"], d))
    out.shutdown_min_delay_s = (int)std::min<long long>(3600, std::max<long long>(10, d));
  out.show_notice = true;   // transparency: students always see every action
  return true;
}

static std::string hhmmss() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char b[16];
  std::strftime(b, sizeof b, "%H:%M:%S", &tm);
  return b;
}

Controller::Controller(const Policy& p, bool no_control, Sender s)
    : pol_(p), no_control_(no_control), send_(std::move(s)) {}

void Controller::start() {
  { std::lock_guard<std::mutex> l(mu_); if (run_) return; run_ = true; }
  th_ = std::thread([this] { worker(); });
}

void Controller::stop() {
  { std::lock_guard<std::mutex> l(mu_); run_ = false; q_.clear(); }
  cv_.notify_all();
  if (th_.joinable()) th_.join();
}

void Controller::flush() { std::lock_guard<std::mutex> l(mu_); q_.clear(); }

void Controller::ack(const std::string& cid, bool ok, Why w) {
  try {
    json a = {{"type", "ctl_ack"}, {"cid", cid}, {"ok", ok}, {"why", ok ? "" : why_str(w)}};
    send_(a.dump(-1, ' ', false, json::error_handler_t::replace));
  } catch (...) {}
}

// guide 4.2, in this order. Step 1 (authed) is checked by the caller in main.cpp.
void Controller::handle(const json& m) {
  std::string cid;     // only a valid cid is echoed back in an ack
  try {
    if (!m.is_object()) return;
    if (m.contains("cid") && m["cid"].is_string()) {
      std::string s = m["cid"].get<std::string>();
      if (valid_cid(s)) cid = s;
    }
    // 2. --no-control: refuse everything
    if (no_control_) { ack(cid, false, Why::denied_policy); return; }
    // 3. types and unknown fields
    for (auto it = m.begin(); it != m.end(); ++it) {
      const std::string& k = it.key();
      if (k != "type" && k != "cid" && k != "act" && k != "ttl" && k != "args") { ack(cid, false, Why::bad_args); return; }
    }
    long long ttl = 0;
    if (cid.empty() || !m.contains("act") || !m["act"].is_string() || !m.contains("ttl") ||
        !get_int(m["ttl"], ttl) || ttl < TTL_MIN_MS || ttl > TTL_MAX_MS) { ack(cid, false, Why::bad_args); return; }
    const json* args = nullptr;
    if (m.contains("args")) {
      if (!m["args"].is_object()) { ack(cid, false, Why::bad_args); return; }
      args = &m["args"];
    }
    const std::string act = m["act"].get<std::string>();
    // 4. act is in the allowlist written in the code
    if (!is_known_act(act)) { ack(cid, false, Why::bad_args); return; }
    // 5. act is switched on in agent.policy
    if (!pol_.allow.count(act)) { ack(cid, false, Why::denied_policy); return; }
    // 6. ttl: counted from now (the moment the agent received it); checked again right before running
    const int64_t recv = steady_ms();
    // 7. same cid seen before: drop it (replay)
    bool dup = false;
    {
      std::lock_guard<std::mutex> l(mu_);
      if (seen_.count(cid)) dup = true;
      else {
        seen_.insert(cid);
        seen_order_.push_back(cid);
        if (seen_order_.size() > SEEN_CIDS) { seen_.erase(seen_order_.front()); seen_order_.pop_front(); }
      }
    }
    if (dup) { std::cerr << "Control: repeated cid dropped\n"; return; }
    // 8. args per act
    Cmd c;
    c.cid = cid; c.act = act; c.ttl_ms = ttl; c.recv_ms = recv;
    if (act == "msg") {
      if (!args || args->size() != 1 || !args->contains("text") || !(*args)["text"].is_string() ||
          !clean_text((*args)["text"].get<std::string>(), c.text)) { ack(cid, false, Why::bad_args); return; }
    } else if (act == "lock") {
      if (args && !args->empty()) { ack(cid, false, Why::bad_args); return; }
    }
    // 9. queue it; the worker thread does the action (this callback must not block)
    {
      std::lock_guard<std::mutex> l(mu_);
      if (!run_ || q_.size() >= MAX_QUEUE) { ack(cid, false, Why::busy); return; }
      q_.push_back(std::move(c));
    }
    cv_.notify_one();
  } catch (...) {
    ack(cid, false, Why::bad_args);
  }
}

Why Controller::run(Cmd& c) {
  c.notice = "ครู สั่ง " + c.act + " เมื่อ " + hhmmss();
  std::cout << c.notice << (c.act == "msg" ? ": " + c.text : std::string()) << '\n';
  if (c.act == "lock") notify(c.notice, "ล็อกหน้าจอ");   // msg shows its own notice in do_act
  return do_act(c);
}

void Controller::worker() {
  for (;;) {
    Cmd c;
    {
      std::unique_lock<std::mutex> l(mu_);
      cv_.wait(l, [&] { return !run_ || !q_.empty(); });
      if (!run_) return;
      c = std::move(q_.front());
      q_.pop_front();
    }
    Why w = Why::failed;
    try {
      if (steady_ms() - c.recv_ms > c.ttl_ms) w = Why::expired;
      else w = run(c);
    } catch (...) { w = Why::failed; }
    ack(c.cid, w == Why::ok, w);
  }
}

}  // namespace ctl
