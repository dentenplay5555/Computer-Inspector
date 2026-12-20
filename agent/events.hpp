#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
// what happens to this pc, for the teacher's notifications (README "Timeline and
// notifications"). events_win.cpp, events_posix.cpp

// how the pc went off the last time, when that was not a proper shutdown. at: ms, 0: it was
struct bad_end {int64_t at=0; std::string what;};      // "" or "blue screen 0x9f"
bad_end last_bad_end();
// called when the agent is told to stop: "off", "restart" or "signout", empty when only
// the agent ends
std::string pc_ending();

class Events {
public:
  // kind and what, as the server knows them: "off", "restart", "signout" (what empty),
  // "app" ("name.exe crashed" / "... stopped responding"),
  // "uac" ("asked", "refused", "allowed name.exe"). from any thread; must not wait long
  explicit Events(std::function<void(const std::string&kind,const std::string&what)> told):told_(std::move(told)) {}
  ~Events() {stop();}
  void start();
  void stop();
private:
  std::function<void(const std::string&,const std::string&)> told_;
  std::thread th_;
#ifdef _WIN32
  unsigned long id_=0;                       // its thread
#endif
};
