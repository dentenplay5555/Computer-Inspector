#pragma once
// containers, images and compose projects that are being made on computers (README "Docker"). in memory: what was made
// is seen on the computers. a job goes to 10 computers at a time, so that a class does not load one image all at once
#include "agent/json.hpp"
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>
class dockjobs {
public:
  static constexpr int AT_ONCE=10; static constexpr int64_t LATE=70*60*1000;      // the helper gives up by itself before
  struct send {std::string pc; nlohmann::json msg;};
  struct end {std::string pc,by,what,why; std::vector<std::string> risks;};
  // what: for people and the log, without anything secret. spec: goes to the helper. cannot: computers that cannot do it, and why
  std::string add(const std::string&by,const std::string&what,nlohmann::json spec,const std::vector<std::string>&ids,const std::map<std::string,std::string>&cannot,int64_t now);
  std::vector<send> next(int64_t now,std::vector<end>&ended);
  bool said(const std::string&pc,const nlohmann::json&m,int64_t now,end&e);           // true: it has ended
  void known(const std::string&pc,const nlohmann::json&list,int64_t now,std::vector<end>&ended);   // after a new connection
  bool stop(const std::string&id,std::string&what);           // the computers that still wait
  nlohmann::json say() const;
  // parts of a request. "" or what is wrong with it
  static std::string spec(const std::string&kind,const nlohmann::json&j,nlohmann::json&out,std::string&what);
private:
  struct one {std::string st="wait",text,line,why,note; int pct=-1; std::vector<std::string> risks; int64_t at=0;};
  struct job {std::string id,by,what,kind,name,of; int64_t at=0; nlohmann::json spec; std::map<std::string,one> pcs;};
  mutable std::mutex mu_; std::deque<job> v_;
};
