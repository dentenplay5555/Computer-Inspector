#pragma once
#include "agent/json.hpp"
#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// what every computer did over up to 90 days (README "Long-term history"): processor, memory, disk, download, upload.
// the last hour as it was reported, then averages with their highest value: 10 seconds for a day, 1 minute for a
// week, 5 minutes for 90 days. trends/<id>.trend has a place for every one of them, so it never grows past 1.1 MB.
// its own lock. nothing about learning and "unusual": that is history.hpp
class trends {
public:
  static constexpr int NV=5; static constexpr const char*NAMES[NV]={"cpu","ram","disk","rx","tx"};
  using vals=std::array<double,NV>;
  static constexpr size_t MOST=1000;
  void open(const std::filesystem::path&dir) {std::lock_guard<std::mutex> l(mu_); dir_=dir;}      // "": only in memory
  void add(const std::string&id,const vals&v,int64_t now);
  // range: 1h, 24h, 7d, 30d, 90d. {step_s, from, to, t:[ms], cpu:[[avg,top],...], ..., on: share of the time it reported}. null: unknown range
  nlohmann::json get(const std::string&id,const std::string&range,int64_t now);
  void drop(const std::string&id);
  void flush(int64_t now,bool force=false);                 // each computer once a minute, not all at the same moment. force: what is not full yet too
private:
#pragma pack(push,2)
  struct rec {uint32_t i=0; uint16_t a[NV]={},m[NV]={};};  // i: the number of its span since 1970; 0: nothing. a: average, m: highest
#pragma pack(pop)
  static_assert(sizeof(rec)==24,"the files depend on it");
  struct sum {int64_t i=0; vals s{},m{}; int n=0;};
  struct pc {std::deque<std::pair<int64_t,vals>> raw; std::array<sum,3> now; std::array<std::vector<rec>,3> wait; int64_t next=0;};
  static rec pack(const sum&s); static double val(int k,uint16_t c); static uint16_t code(int k,double v);
  void write(const std::string&id,pc&p); std::vector<rec> read(const std::string&id,int tier) const;
  std::filesystem::path path(const std::string&id) const {return dir_/(id+".trend");}
  mutable std::mutex mu_; std::filesystem::path dir_; std::map<std::string,pc> v_; bool told_=false;
};
