#pragma once
#include "json.hpp"
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
// the teacher's screen in a window on the student's desktop (README "Showing your screen").
// the student may move it, make it larger and work beside it; closing it asks first, and the
// teacher is told

// the window (show_win.cpp; show_posix.cpp with show_mac.mm and show_linux.cpp)
std::string show_open();                     // "" when it is up, else why not. at most 5 s
bool show_picture(const char*jpg,size_t n);  // false: it cannot be shown. waits until it is taken
bool show_closed();                          // the student closed it, or ended its program
void show_close();

#ifndef _WIN32
int show_main();                             // agent --show-window: the window itself
// between the two: a socket as its input. in: 4 bytes length (this computer's order) and the
// jpeg; out: one letter each
enum : char {SHOW_READY='r',SHOW_TAKEN='k',SHOW_BAD='b',SHOW_CLOSED='c',SHOW_NO='n'};   // n: then the reason, and the end
#endif

// both languages, like every text the agent shows
extern const char*const SHOW_TITLE;
extern const char*const SHOW_ASK;
extern const char*const SHOW_MORE;
extern const char*const SHOW_YES;
extern const char*const SHOW_NOT;

// opens and closes it and gives it the newest picture, on a thread of its own
class Show {
public:
  explicit Show(std::function<void(const std::string&)> say);   // to the server
  ~Show();
  void set(bool on);                         // on again: the window comes back after it was closed
  void picture(const std::string&bin);       // shp::pack
private:
  void run();
  std::function<void(const std::string&)> say_;
  std::mutex mu_; std::condition_variable cv_;
  bool on_=false,quit_=false; uint64_t turn_=0;
  std::string next_;
  std::thread th_;
};
