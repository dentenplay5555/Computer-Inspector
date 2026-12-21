#pragma once
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// questions to the students with answers to choose from (README "Polls"). one is open at a time;
// the newest ones are kept in polls.json. its own lock
struct question {
  std::string id,q; std::vector<std::string> opts;
  std::string kind,target,to,by;             // kind: all, group, pc. to: the same for people
  int64_t at=0,ended=0; bool show=false;     // show: the students see the result at the end
  std::map<std::string,int> votes;           // by computer
  std::vector<int> sums() const;
  // is it on the students' screens? the result stays for a while
  bool live(int64_t now) const {return !ended||(show&&now-ended<SHOW_MS);}
  static constexpr int64_t SHOW_MS=5*60*1000;
};
class polls {
public:
  static constexpr size_t KEEP=20,MIN=2,MOST=6;
  void open(const std::filesystem::path&file);
  std::vector<question> list() const;            // newest first
  bool last(question&p) const;
  std::string start(question p);                 // "" or "open": another one is not over yet
  bool end(const std::string&id,int64_t now,question&p);
  bool drop(const std::string&id,question&p);
  std::string vote(const std::string&id,const std::string&pc,int i);   // "" or "closed"
private:
  void save();                               // with mu_
  mutable std::mutex mu_;
  std::filesystem::path file_;
  std::deque<question> v_;
};
