#pragma once
#include "agent/json.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
// programs that can be installed on the computers, and the orders to do it (README "Installing
// software"): software.json, the installers in software/. its own lock
class software {
public:
  static constexpr int64_t WAIT=7ll*24*3600*1000,LONGEST=45ll*60*1000;    // for one that is off; for one that says nothing more
  static constexpr int AT_ONCE=8;
  struct item {std::string id,name,kind,win,lin,args,match,file,os,sha; uint64_t size=0;};    // kind: "pkg" (win: winget, lin: package) or "file". match: its name in the inventory
  struct pc {int st=0; std::string why,note; int64_t at=0; std::string conn;};         // st: 0 waits, 1 busy, 2 done, 3 failed, 4 cancelled
  struct job {std::string id,op,to,by; item it; int64_t at=0,made=0; std::map<std::string,pc> pcs;};    // it.kind "name": a program of the inventory, it.name
  struct order {std::string pc; nlohmann::json msg;};
  struct end {job j; std::string pc,why,note;};
  void open(const std::filesystem::path&dir);
  nlohmann::json say() const;                // {items,jobs}
  uint64_t rev() const;                      // another one: something changed
  bool find(const std::string&id,item&i) const;
  std::string begin(const std::string&by,const std::string&name,uint64_t size,std::string&f);     // an upload, like updates
  std::string data(const std::string&by,const std::string&f,uint64_t at,const std::string&d,uint64_t&have,bool&ready);
  std::string set(item&i,const std::string&f);         // f: the upload, "" keeps the file. "" or why not
  bool drop(const std::string&id,std::string&name);
  std::string add(job&j);
  bool cancel(const std::string&id,job&j);   // those that wait
  // here: the computers with a helper that can do it, their system and the nonce of their connection. what to send now
  std::vector<order> tick(int64_t now,const std::map<std::string,std::pair<std::string,std::string>>&here,std::vector<end>&ended);
  std::string piece(const std::string&pc,const std::string&job,uint64_t at) const;
  bool ended(const std::string&pc,const std::string&job,const std::string&why,const std::string&note,int64_t now,end&e);
  static std::string os_of(const std::string&file);    // "windows", "linux", "macos" or ""
private:
  void save();                               // with mu_
  void tidy();
  std::filesystem::path path(const std::string&sha) const {return dir_/"software"/sha;}
  mutable std::mutex mu_;
  std::filesystem::path dir_;
  std::vector<item> v_; std::vector<job> jobs_; uint64_t rev_=1;
  std::string up_,by_,name_; uint64_t size_=0,have_=0;
};
