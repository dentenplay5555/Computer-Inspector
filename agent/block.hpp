#pragma once
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
// closes the programs the teacher has blocked (README "Blocked programs")

struct proc {
  int pid=0,ppid=0;
  std::string name;                          // as shown to people: "RobloxPlayerBeta.exe", "Roblox"
  std::vector<std::string> also;             // other names it goes by: the one inside the file, its .app
  std::string path;
  bool system=false;                         // in the system's own folders, or it would not say
};
// block_win.cpp, block_posix.cpp: programs of this desktop session's user. known: pid and name
// of ones already looked at, for which the slow part (reading the file) is skipped
std::vector<proc> proc_list(const std::set<std::string>&known);
proc proc_of(int pid);                       // one of them; name empty: not to be seen
std::string proc_key(const proc&p);
std::string proc_end(const proc&p,bool again);   // "" or why not. again: it was asked before
struct open_app {std::string name,desc;};
std::vector<open_app> open_apps();           // what the student has open, for the teacher to pick from
int own_pid();
std::set<int> own_procs(const std::vector<proc>&all);   // the agent and what started it (a script in a console)

class Blocker {
public:
  // told: a program was closed, or could not be (why). at most once a minute for each program
  explicit Blocker(std::function<void(const std::string&app,const std::string&why)> told):told_(std::move(told)) {}
  ~Blocker() {stop();}
  void start();
  void stop();
  void set(const std::vector<std::string>&rules);   // replaces the list; empty: nothing is blocked
  bool on();
private:
  void run();
  void scan(const std::vector<std::string>&rules);
  std::function<void(const std::string&,const std::string&)> told_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::vector<std::string> rules_;
  bool end_=false,fresh_=false;
  std::thread th_;
  std::set<std::string> known_;              // looked at and not blocked; run() only, like the rest
  std::set<std::string> asked_;
  std::map<std::string,int64_t> last_;       // program -> when it was last told
};
