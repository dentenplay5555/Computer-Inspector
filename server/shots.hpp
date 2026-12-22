#pragma once
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// screenshots for a teacher (README "Screenshots"). they are only in memory, until the browser has them. few computers
// are asked at a time, and no more while the browser has not fetched what is there: a whole school at once would
// otherwise fill the network and the memory. its own lock
class shots {
public:
  static constexpr size_t AT_ONCE=6,HELD=16,MAX_JOBS=4,MAX_PIC=8*1024*1024;    // AT_ONCE, HELD: of one job
  static constexpr int64_t ANSWER_MS=20000,LEFT_MS=30000;    // LEFT_MS: the browser no longer asks
  enum {WAIT,ASKED,READY,TAKEN,FAILED};
  struct pic {int st=WAIT; std::string why,jpg; int64_t at=0; uint64_t n=0;};
  struct job {std::string id,by; bool tell=true; int64_t seen=0; std::map<std::string,pic> pcs;};
  struct want {uint64_t n; std::string pc; bool tell;};
  bool start(const std::string&id,const std::string&by,bool tell,const std::vector<std::string>&ids,int64_t now);    // false: too many jobs
  std::vector<want> next(int64_t now);       // whom to ask now
  bool came(uint64_t n,const std::string&pc,std::string jpg,const std::string&why,int64_t now);    // jpg empty: why not
  void gone(const std::string&pc);           // its connection ended
  // the state of a job; taken: pictures the browser has. false: there is no such job of this person
  bool get(const std::string&id,const std::string&by,const std::vector<std::string>&taken,int64_t now,job&j);     // without the pictures
  bool read(const std::string&id,const std::string&by,const std::string&pc,std::string&jpg);
  void end(const std::string&id,const std::string&by);
private:
  std::mutex mu_;
  std::map<std::string,job> v_;
  uint64_t n_=0;
};
