#pragma once
#include "agent/json.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// what every computer was like, day by day, and what in it speaks for maintenance (README "Maintenance suggestions").
// wear.json. one reading never says anything: each kind needs several days. its own lock
class wear {
public:
  static constexpr int DAYS=120; static constexpr int64_t DAY=86400000;
  struct day {int64_t d=0; double disk=-1,tsum=0,tmax=-1; int tn=0; int64_t up=-1; int bat=-1;};
  struct now_of {double disk=-1; int temp=-1,bat=-1; int64_t up=-1;};      // -1: not known
  void open(const std::filesystem::path&file);
  void add(const std::string&pc,const now_of&x,int64_t now);
  void drop(const std::string&pc);
  void save(bool force,int64_t now);                       // at most once in an hour, and only what changed
  // crashes, hangs: when, of the last 30 days. {pcs:[{id,days,why:[{k,...}]}], few:[ids with too few days]}
  nlohmann::json find(const std::vector<std::string>&pcs,const std::map<std::string,std::pair<std::vector<int64_t>,std::vector<int64_t>>>&bad,int64_t now) const;
private:
  mutable std::mutex mu_;
  std::filesystem::path file_;
  std::map<std::string,std::vector<day>> v_;               // oldest first
  bool dirty_=false; int64_t saved_=0;
};
