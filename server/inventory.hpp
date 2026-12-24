#pragma once
#include "agent/json.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>
// what the computers are made of and what is installed there, as they told it the last time
// (README "Inventory"). kept in inventory.json. its own lock, taken last
class inventory {
public:
  void open(const std::filesystem::path&file);
  bool set(const std::string&id,const nlohmann::json&data,int64_t now);   // checked and cut: it comes from a pc
  void drop(const std::string&id);
  void flush(int64_t now,bool force=false);  // writes what changed, at most every 20 s: with 500 computers the file has megabytes
  // is a program there: 0 not known, 1 no, 2 yes with its version (of several the newest), as less says
  std::map<std::string,std::pair<int,std::string>> has(const std::string&what,const std::vector<std::string>&ids,int(*less)(const std::string&,const std::string&)) const;
  int64_t at(const std::string&id) const;    // 0: not known yet
  nlohmann::json all(const std::set<std::string>&of) const;    // [{id,at,n,hw}]
  nlohmann::json one(const std::string&id) const;              // {id,at,hw,sw}, or null
  // programs with this in their name: {found:[{name,pcs:[{id,ver}]}], none:[ids], unknown:[ids]}
  nlohmann::json find(const std::string&what,const std::vector<std::string>&ids) const;
private:
  struct item {int64_t at=0; nlohmann::json hw,sw;};
  void save();                               // with mu_
  mutable std::mutex mu_;
  std::filesystem::path file_;
  std::map<std::string,item> v_; bool dirty_=false; int64_t saved_=0;
};
