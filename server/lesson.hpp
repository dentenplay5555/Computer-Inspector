#pragma once
#include "agent/json.hpp"
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// class sessions (README "Class sessions"): one runs at a time. it counts who is there and what
// happens; the report stays in lessons.json. its own lock, taken last
struct lesson {
  struct pc {int64_t first=0,last=0,ms=0; int drops=0,hands=0; std::vector<std::pair<int64_t,int64_t>> away;};   // ms: connected while it ran. away: from, to (0: not back)
  struct file {int64_t at=0; std::string pc,name; uint64_t size=0;};
  struct poll {int64_t at=0; std::string q; std::vector<std::string> opts; std::vector<int> sums;};
  struct act {int64_t at=0; std::string by,what;};
  std::string id,name,kind,target,to,by;     // kind, target: as for polls
  int64_t start=0,end=0,ms=0;                // ms: without the pauses
  bool paused=false;
  nlohmann::json undo;                       // what its template turned on, turned off again at the end: {lists,focus,chat}
  std::map<std::string,pc> pcs;              // every computer of the class, also those that never came
  std::vector<file> files; std::vector<poll> polls; std::vector<act> acts;
  nlohmann::json works=nlohmann::json::array();      // its assignments at the end: {title,at,due,files,missing}
  size_t more=0;                             // actions beyond MOST_ACTS
};
class lessons {
public:
  static constexpr size_t KEEP=100,MOST_ACTS=500,MOST_FILES=1000,MOST_AWAY=50;
  static constexpr int64_t LONGEST=12ll*3600*1000;       // one that nobody ended
  ~lessons() {std::lock_guard<std::mutex> l(mu_); if (dirty_) save();}
  void open(const std::filesystem::path&file);
  std::string start(lesson l);               // "" or "open"
  std::string pause(bool on);                // "" or "none"
  bool end(int64_t now,lesson&l);
  void undo(const nlohmann::json&u);         // of the one that runs
  bool drop(const std::string&id,std::string&name);      // a report
  bool running(lesson&l) const;
  bool get(const std::string&id,lesson&l) const;
  std::vector<lesson> list() const;          // reports, newest first
  // once a second. here: the computers of the class, and whether they are connected. true: it ran too long
  bool tick(int64_t now,const std::map<std::string,bool>&here);
  void hand(const std::string&pc);
  void file(int64_t now,const std::string&pc,const std::string&name,uint64_t size);
  void poll(int64_t now,const std::string&q,const std::vector<std::string>&opts,const std::vector<int>&sums);
  void works(const nlohmann::json&w);
  void act(int64_t now,const std::string&by,const std::string&what);
  static nlohmann::json say(const lesson&l,bool all);    // all: the whole report
private:
  void save();                               // with mu_
  mutable std::mutex mu_;
  std::filesystem::path file_;
  std::deque<lesson> v_;                     // the first may be running
  bool on() const {return !v_.empty()&&!v_.front().end;}
  std::map<std::string,bool> was_; int64_t last_=0,saved_=0; bool dirty_=false;     // dirty: actions that are not saved yet
};
