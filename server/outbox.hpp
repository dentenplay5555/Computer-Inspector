#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
// files on their way from the dashboard to the computers (README "Sending files"). kept in
// shared-files next to the server until everyone has them, at most a day. has its own lock
class outbox {
public:
  static constexpr int64_t KEEP_MS=24LL*60*60*1000;
  static constexpr size_t MAX_POST=4*1024*1024,MAX_ACTIVE=40;
  static constexpr uint64_t MAX_ALL=10ull*1024*1024*1024;
  struct target {int st=0; uint64_t at=0; int64_t last=0; std::string why;};   // st: 0 to come, 1 has it, 2 failed
  struct file {
    std::string id,name,by,who; uint64_t size=0,have=0; int64_t made=0,last=0;
    bool ready=false,over=false,off=false;   // all of it is here; nobody needs it any more; cancelled
    std::string sha; std::map<std::string,target> to;
    std::string dir; bool full=false;        // from the file manager: into this folder, through the helper
  };
  struct offer {std::string id,name,sha; uint64_t size=0; std::string dir;};
  outbox();
  ~outbox();
  void open(const std::filesystem::path&dir);          // empties it: nothing survives a restart
  // "" and the id, or "name", "size", "no computers", "too many", "disk"
  std::string make(const std::string&by,const std::string&name,uint64_t size,const std::string&who,const std::vector<std::string>&ids,int64_t now,std::string&id,const std::string&dir={},bool full=false);
  // the next bytes. "" or "unknown", "at" (have: where to go on), "size", "disk". ready: that was all
  std::string data(const std::string&id,const std::string&by,uint64_t at,const std::string&d,int64_t now,uint64_t&have,bool&ready);
  bool cancel(const std::string&id,const std::string&by,bool any,file&f);   // any: also somebody else's
  std::vector<file> list() const;                      // newest first
  // full: asked by the computer's helper. the student's agent never gets what is meant for that
  std::vector<offer> offers(const std::string&pc,bool full) const;
  std::string piece(const std::string&pc,bool full,const std::string&id,uint64_t at,int64_t now);   // "" when it may not have it
  // how it ended on one computer (why "": it has it). true: that was the last one, f is the result
  bool ended(const std::string&pc,bool full,const std::string&id,const std::string&why,file&f);
  std::vector<file> tick(int64_t now);                 // gives up old ones; those are returned
private:
  struct sum;
  std::filesystem::path path(const std::string&id) const {return dir_/id;}
  void drop(file&f);                                   // with mu_
  mutable std::mutex mu_;
  std::filesystem::path dir_;
  std::vector<file> v_;                                // guarded by mu_, oldest first
  std::map<std::string,std::unique_ptr<sum>> sums_;    // of those still coming in
};
