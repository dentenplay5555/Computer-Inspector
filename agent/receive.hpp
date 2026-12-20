#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
// files from the teacher (README "Sending files"): one after the other into the student's
// downloads folder. nothing is ever opened or overwritten
bool is_student(std::string&why);            // does the agent run as the one who sits here? why: if not
class Receiver {
public:
  struct offer {std::string id,name,sha; uint64_t size=0; std::string dir;};   // dir: from the file manager; else the downloads folder
  // get: asks for the piece at that place. done: how it ended, why "" when the file is there
  Receiver(std::function<void(const std::string&id,uint64_t at)> get,std::function<void(const std::string&id,const std::string&why,const std::string&name)> done,
           std::function<void(const std::string&title,const std::string&text)> notice=nullptr);   // none: the helper, which has no downloads folder
  ~Receiver();
  void set(const std::vector<offer>&all);    // everything that waits for this computer; goes on where it stopped
  void piece(const std::string&bin);
  void tick();                               // once a second
private:
  struct sum;
  void next();                               // these with mu_
  void close();
  void finish();
  void fail(const std::string&why);
  std::function<void(const std::string&,uint64_t)> get_;
  std::function<void(const std::string&,const std::string&,const std::string&)> done_;
  std::function<void(const std::string&,const std::string&)> notice_;
  std::mutex mu_;
  std::vector<offer> wait_;
  offer cur_;                                // id "": none
  uint64_t at_=0;
  std::filesystem::path dir_,tmp_;
  std::ofstream out_;
  std::unique_ptr<sum> sum_;
  std::map<std::string,std::pair<std::string,std::string>> over_;   // id -> why, name: told again if the server did not hear it
  std::vector<std::string> fresh_;           // came since the last notice
  int quiet_=0;                              // seconds since the last one: one notice for all
};
