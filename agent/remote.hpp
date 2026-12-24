#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include "json.hpp"

// full-resolution view: sends h.264 while the teacher has the view open (common/remote_proto.hpp)
class Remote {
public:
  using send_fn=std::function<void(const std::string&)>;
  Remote(send_fn bin,send_fn text): bin_(std::move(bin)),text_(std::move(text)) {}
  ~Remote() {stop();}
  static bool supported();                   // this system can do it
  static bool can_control();                 // mouse and keyboard too
  void start();
  void stop();                               // call before ws.stop()
  void handle(const std::string& type,const nlohmann::json& j);   // only after signing in
  void reopen() {if (on_) switch_=true;}     // begin capturing anew
  void off();                                // also when the connection is lost
  std::atomic<bool> disabled{false};         // --no-remote / --no-view
  std::atomic<bool> no_input{false};         // --no-control

private:
  struct sent_t {uint32_t seq; int64_t at;};
  struct seen_t {double sum=0,min=0; int count=0;};   // delays, capture to shown and confirmed, ms
  void loop();
  void session();
  void input(const nlohmann::json& e);
  void draw(const nlohmann::json& j);
  void control(bool on);
  void state(const char* s,const std::string& why=std::string());
  void screens_state(const char* s,const std::string& why=std::string());   // with the list of monitors
  bool live(int64_t gen) const {return run_&&gen_==gen&&on_;}
  send_fn bin_,text_;
  std::thread th_;
  std::atomic<bool> run_{false},on_{false},want_key_{false},switch_{false};   // switch_: another monitor was chosen
  std::atomic<bool> ctl_{false},paused_{false};   // remote control is on; the screen cannot be read
  std::atomic<int64_t> gen_{0};              // counts starts, so a quick off/on is seen as a new one
  std::atomic<int> fps_{30},kbps_{8000};
  std::mutex mu_;                            // guards sent_, seen_
  std::condition_variable cv_;
  std::deque<sent_t> sent_;                  // frames the browser has not confirmed yet
  std::string shown_;                        // the monitors as last told to the server (session thread)
  seen_t seen_;                              // since last looked at
  uint32_t seq_=0;                           // never starts over, so late answers do no harm
};
