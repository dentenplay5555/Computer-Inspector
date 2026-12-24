#pragma once
#include "agent/json.hpp"
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// programs that computers have to have, and from which version on (README "Required programs"). comply.json. its own lock
class comply {
public:
  static constexpr size_t MOST=100;
  struct rule {std::string id,name,match,min,os,group;};   // match: part of the name in the inventory. min: "", a version, or "latest": the newest in the room.
                                                            // os: "", windows, linux, macos. group: "" all computers
  void open(const std::filesystem::path&file);
  std::vector<rule> list() const;
  std::string set(rule&r);                                  // id "": a new one. "" or why not
  bool drop(const std::string&id,std::string&name);
  static int cmp(const std::string&a,const std::string&b);  // versions: <0, 0, >0. 1:24.10-3 is newer than 24.9
  static bool has_number(const std::string&v);
private:
  mutable std::mutex mu_;
  std::filesystem::path file_;
  std::vector<rule> v_;
  bool save();
};
