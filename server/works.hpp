#pragma once
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// assignments (README "Assignments"): students hand in files, with their name, until it is closed. kept in
// one folder: log.json and the files, by their id. nothing goes by itself, only when a teacher deletes it.
// its own lock
class works {
public:
  static constexpr uint64_t MAX_FILE=200ull*1024*1024,MAX_ONE=3584ull*1024*1024,MAX_ALL=20ull*1024*1024*1024;   // MAX_ONE: fits in one zip
  static constexpr size_t MOST=100,MAX_PC=20;    // assignments; files of one computer for one of them
  struct file {std::string f,pc,student,name; uint64_t size=0; int64_t at=0; bool late=false;};
  struct work {
    std::string id,title,text,kind,target,to,by,lesson;    // kind, target, to: as for polls. lesson: the class session it ends with
    int64_t at=0,due=0,ended=0; bool hard=false;           // hard: nothing after the deadline
    std::vector<file> files;
    bool open(int64_t now) const {return !ended&&!(hard&&due&&now>=due);}
  };
  void open(const std::filesystem::path&dir);
  std::vector<work> list() const;            // newest first
  bool get(const std::string&id,work&w) const;
  bool add(work w);                          // false: there are too many
  bool close(const std::string&id,bool on,int64_t now,work&w);     // on false: open again, also after its deadline
  bool drop(const std::string&id,work&w);
  // a file, one at a time for a computer. "" or why not. the same student's file of the same name is replaced
  std::string begin(const std::string&id,const std::string&pc,const std::string&student,const std::string&name,uint64_t size,int64_t now,std::string&f);
  bool loading(const std::string&pc,const std::string&f) const;
  std::string piece(const std::string&pc,const std::string&f,uint64_t at,const std::string&d,int64_t now,uint64_t&have,file&done,work&w);   // done.f: set when it is complete
  bool read(const std::string&id,const std::string&f,uint64_t at,size_t most,std::string&d,file&x,work&w) const;
  bool tick(int64_t now);                    // true: one reached its end
private:
  struct upload {std::string id; file x; uint64_t have=0; int64_t last=0;};
  bool save();                               // these with mu_
  work*find(const std::string&id);
  mutable std::mutex mu_;
  std::filesystem::path dir_;
  std::deque<work> v_;
  std::map<std::string,upload> up_;          // by computer
};
