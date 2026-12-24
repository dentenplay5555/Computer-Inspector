#pragma once
#include "agent/json.hpp"
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
// the file manager's side on a pc (README "File manager"), in the agent (the student's rights)
// and in the helper (all rights). {"type":"fs","n",op,...} -> {"type":"fs_ack","n","ok","why",...};
// a piece of a file comes back binary: "R", n, the file's size and time (8 bytes each), the bytes
class Filer {
public:
  static constexpr size_t PIECE=1024*1024,MOST=3000;
  using text=std::function<void(const std::string&)>;
  // trash: moves one thing to the recycle bin, "" or why not. none: deleting is for good
  // more: answers what is no file action, in the same order (the helper: services)
  using other=std::function<nlohmann::json(const std::string&op,const nlohmann::json&m)>;
  Filer(text say,text bin,std::function<std::string(const std::string&)> trash,other more=nullptr);
  ~Filer();
  void push(const nlohmann::json&m);         // done one after the other, on its own thread
private:
  void run();
  nlohmann::json one(const nlohmann::json&m,std::string&raw);
  text say_,bin_;
  std::function<std::string(const std::string&)> trash_;
  other more_;
  std::mutex mu_; std::condition_variable cv_;
  std::deque<nlohmann::json> q_; bool end_=false;
  std::thread th_;
};
// a folder by its real name, without links in it: what the list shows and the receiver checks
std::string real_folder(const std::string&dir);   // "" when it is none
