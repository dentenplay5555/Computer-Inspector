#pragma once
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// what students write and send to the teacher, the answers, and raised hands (README "Student
// messages"). kept in one folder: log.json and the files, by their id. its own lock
class chat {
public:
  static constexpr uint64_t MAX_FILE=200ull*1024*1024,MAX_ALL=4ull*1024*1024*1024;
  static constexpr size_t MAX_PC=200;        // messages kept for one computer
  static constexpr int64_t KEEP_MS=30ll*24*3600*1000;
  struct entry {uint64_t n=0; int64_t at=0; std::string who,text,f,name; uint64_t size=0;};   // who: the teacher, "" the student. f: a file
  struct info {size_t fresh=0,all=0; int64_t hand=0;};     // fresh: from the student, no teacher has seen them
  void open(const std::filesystem::path&dir);
  std::map<std::string,info> sums() const;
  std::vector<entry> get(const std::string&pc) const;
  void add(const std::string&pc,const std::string&who,const std::string&text,int64_t now);
  void seen(const std::string&pc,uint64_t n);
  bool clear(const std::string&pc);
  // a file from a student, one at a time for a computer. "" or why not
  std::string begin(const std::string&pc,const std::string&name,uint64_t size,int64_t now,std::string&id);
  std::string piece(const std::string&pc,const std::string&id,uint64_t at,const std::string&d,int64_t now,uint64_t&have,entry&done);   // done.f: set when it is complete
  bool read(const std::string&pc,const std::string&id,uint64_t at,size_t most,std::string&d,entry&e) const;
  bool hand(const std::string&pc,bool up,int64_t now);     // false: was so already
  void lower_all();
  void tick(int64_t now);                    // what is too old goes
private:
  struct box {std::deque<entry> v; uint64_t seen=0; int64_t hand=0;};
  struct upload {std::string id,name; uint64_t size=0,have=0; int64_t last=0;};
  void save();                               // these with mu_
  void trim(box&b,int64_t now);
  void drop(const entry&e);
  mutable std::mutex mu_;
  std::filesystem::path dir_;
  std::map<std::string,box> v_;
  std::map<std::string,upload> up_;
  uint64_t n_=0;
};
