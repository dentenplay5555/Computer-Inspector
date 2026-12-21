#pragma once
#include "block.hpp"
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
// focus mode (README "Focus mode"): only the teacher's programs stay on the screen. windows of
// others are hidden and never closed, so no work is lost; they come back at the end

struct fwin {std::string id; proc p;};       // a window, on macos an app
// focus_win.cpp, focus_mac.mm, focus_linux.cpp. all from one thread
std::string focus_cannot();                  // "" or why this desktop does not let programs do it
std::vector<fwin> focus_windows();           // what can be seen now
void focus_hide(const fwin&w);
void focus_show(const fwin&w);
void focus_left();                           // shows what an agent that was killed had hidden

class Focus {
public:
  // told: a program was hidden, or stays on the screen (why). at most once a minute for each
  explicit Focus(std::function<void(const std::string&app,const std::string&why)> told):told_(std::move(told)) {}
  ~Focus() {stop();}
  void start();
  void stop();                               // everything comes back
  struct rules {bool on=false; std::vector<std::string> apps,sites; int64_t until=0;};   // apps empty: any program. until: ms, 0 open
  void set(rules r);
  bool on();
private:
  void run();
  void scan(const std::vector<std::string>&apps);
  void restore();
  void tell(const std::string&app,const std::string&why);
  std::function<void(const std::string&,const std::string&)> told_;
  std::mutex mu_;
  std::condition_variable cv_;
  rules r_;
  bool end_=false,fresh_=false;
  std::thread th_;
  std::vector<fwin> hidden_;                 // run() only, like the rest
  std::map<std::string,std::pair<int,std::string>> tries_;   // window -> how often, program
  std::map<std::string,int64_t> last_;
  std::set<int> own_;
};
