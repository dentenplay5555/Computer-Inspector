#pragma once
#include "agent/json.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
// how much AI coding tools were used on the computers, as agent/aiuse.hpp counts it: numbers only (README "AI usage").
// aiuse.json, one entry for each person on a computer, 90 days. its own lock
class aiuse {
public:
  void open(const std::filesystem::path&f);
  void set(const std::string&pc,const nlohmann::json&d,int64_t now);
  void drop(const std::string&pc);
  // the last n days: {from, rows:[{pc,who,tool,model,n,in,out,read,write,last}], days:[[day,tool,n,in+out]], limits:[{pc,who,used,minutes,resets}], pcs: how many said something}
  nlohmann::json list(int days,int64_t now) const;
  void flush(int64_t now,bool force=false);
private:
  struct one {nlohmann::json tools; int64_t at=0;};
  mutable std::mutex mu_; std::filesystem::path file_; std::map<std::string,std::map<std::string,one>> v_; bool dirty_=false; int64_t saved_=0;
};
