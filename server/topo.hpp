#pragma once
#include "agent/json.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>
// which computers share a network, a gateway and a wi-fi point, and what they have in common when they fail
// (README "Network map"). topo.json. made of what the computers know already: nothing is scanned. its own lock
class topo {
public:
  struct pc_of {std::string id; bool on=false;};
  void open(const std::filesystem::path&file);
  bool set(const std::string&pc,const nlohmann::json&d,int64_t now);       // what look_topo of the agent says. false: not usable
  int64_t at(const std::string&pc) const;                                   // when it was last heard; 0: never
  void drop(const std::string&pc);
  bool name(const std::string&mac,const std::string&text);                  // "" takes the name away. false: no such address
  // computers that went away together, and the ones that are left. kept as evidence. returns what they share, or ""
  std::string lost(const std::set<std::string>&ids,const std::set<std::string>&rest,int64_t now);
  // {segs:[{k,net,gw,gwmac,pcs:[{id,on,kind,mbps,ap,ip,mac,at}],aps:[{mac,ssid,name}],devs:[{ip,mac,name,what,by}],risks:[{k,...}]}], none:[ids]}
  nlohmann::json map(const std::vector<pc_of>&pcs,int64_t now) const;
  void flush(int64_t now,bool force=false);                                 // at most every 20 s
  static std::string mac_of(const std::string&s);                           // aa:bb:cc:dd:ee:ff, or "" for none, groups and broadcast
private:
  struct one {nlohmann::json d; int64_t at=0;};
  struct out {int64_t at=0; std::string k; int n=0,of=0; bool all=false;};  // k: a segment, or "ap " and the point's address
  std::map<std::string,std::string> keys() const;                           // computer -> segment. with mu_
  mutable std::mutex mu_;
  std::filesystem::path file_;
  std::map<std::string,one> v_; std::map<std::string,std::string> names_; std::vector<out> outs_;
  bool dirty_=false; int64_t saved_=0;
};
