#pragma once
// Limited host control (guide Limited Host Control, section 4).
// Allowlist only. No shell. Every field is checked here, not trusted from the server.
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include "agent/json.hpp"

namespace ctl {

enum class Why { ok, denied_policy, bad_args, expired, unsupported_os, failed, busy };
const char* why_str(Why w);

// limits (these fill the ____ blanks of the guide)
constexpr size_t    MAX_CID_LEN    = 40;      // cid: [a-zA-Z0-9-], 1..40 chars
constexpr long long TTL_MIN_MS     = 1000;
constexpr long long TTL_MAX_MS     = 30000;
constexpr size_t    MAX_TEXT_CP    = 200;     // msg.text: 1..200 characters
constexpr size_t    MAX_TEXT_BYTES = 800;     // 200 characters * 4 bytes (utf-8)
constexpr size_t    SEEN_CIDS      = 256;     // how many recent cids are remembered (replay)
constexpr size_t    MAX_QUEUE      = 8;       // pending commands; more -> "busy"

struct Policy {
  std::set<std::string> allow;          // default: empty = everything off
  std::set<std::string> close_allow;    // for close_app (later step)
  int  shutdown_min_delay_s = 30;       // for shutdown (later step)
  bool show_notice = true;              // parsed, but notices are always shown
};

// false = no usable file; `out` is then empty (everything off) and `err` says why
bool load_policy(const std::string& path, Policy& out, std::string& err);

// the allowlist that is written into the code
bool is_known_act(const std::string& act);

// utf-8 check + strip control characters. false = empty, too long or invalid
bool clean_text(const std::string& in, std::string& out);

struct Cmd {
  std::string cid, act, text, notice;
  long long   ttl_ms  = 0;
  int64_t     recv_ms = 0;              // steady clock, when the agent received it
};

// ---- implemented per OS (ctl_linux.cpp, ctl_stub.cpp) ----
bool notify(const std::string& title, const std::string& body);   // best effort
Why  do_act(const Cmd& c);

class Controller {
 public:
  using Sender = std::function<void(const std::string&)>;
  Controller(const Policy& p, bool no_control, Sender send);
  ~Controller() { stop(); }
  Controller(const Controller&) = delete;
  Controller& operator=(const Controller&) = delete;

  void start();
  void stop();
  void flush();                               // drop pending commands (connection lost)
  void handle(const nlohmann::json& m);       // call only for an authed connection; never blocks

 private:
  void worker();
  Why  run(Cmd& c);
  void ack(const std::string& cid, bool ok, Why w);

  Policy pol_;
  bool no_control_;
  Sender send_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<Cmd> q_;
  bool run_ = false;
  std::thread th_;
  std::set<std::string> seen_;
  std::deque<std::string> seen_order_;
};

}  // namespace ctl
