#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
// the programs for the computers (README "Updates"): updates/<agent|helper>-<system>-<arch>,
// the newest of each. its own lock
class updates {
public:
  struct build {std::string kind,os,arch,sha; uint64_t size=0; int64_t at=0;};
  updates(); ~updates();
  void open(const std::filesystem::path&dir);
  std::vector<build> list() const;
  bool find(const std::string&kind,const std::string&os,const std::string&arch,build&b) const;
  // an upload: one at a time, a new one ends the one before. "" or why not
  std::string begin(const std::string&by,uint64_t size,std::string&id);
  std::string data(const std::string&by,const std::string&id,uint64_t at,const std::string&d,uint64_t&have,build&b,bool&ready);
  bool drop(const std::string&kind,const std::string&os,const std::string&arch);
  std::string piece(const build&b,uint64_t at) const;     // "" when that build is no longer here
  static bool what(const std::filesystem::path&p,build&b);   // what program a file is; false: none of ours
private:
  std::filesystem::path path(const build&b) const;
  mutable std::mutex mu_;
  std::filesystem::path dir_;
  std::vector<build> v_;
  std::string id_,by_; uint64_t size_=0,have_=0;
};
