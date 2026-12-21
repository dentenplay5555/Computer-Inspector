#pragma once
// installs and removes programs on this pc for the server (README "Installing software"). one
// at a time, on a thread of its own. install.cpp; install_win.cpp and install_posix.cpp do it
//   server: {"type":"sw",job,op,kind,what,file,size,sha,args}   again after every new connection
//   helper: {"type":"sw_get",job,at} -> binary: "I", where it belongs (8 bytes, big-endian), the bytes
//           {"type":"sw_done",job,ok,why,note}
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct sw_order {
  std::string job,op;                        // op: "install" or "remove"
  std::string kind,what;                     // "pkg": its id for winget or the package manager; "file": an installer; "name": a program that is there
  std::string file,sha,args; uint64_t size=0;
};
// "" or why not. note: worth knowing though it worked, "restart". file: the installer that was loaded
std::string sw_do(const sw_order&o,const std::filesystem::path&file,const std::atomic<bool>&stop,std::string&note);
bool sw_name_ok(const std::string&s);        // a package id, and never an option
std::string sw_tail(std::string s);          // the last lines of what a program printed

class Installer {
public:
  Installer(std::function<void(const std::string&job,uint64_t at)> get,std::function<void(const std::string&job,const std::string&why,const std::string&note)> done);
  ~Installer();
  void order(const sw_order&o);
  void piece(const std::string&bin);
private:
  struct sum;
  void go();                                 // with mu_: everything is here
  void end(const std::string&why,const std::string&note);      // with mu_
  void clean();
  std::function<void(const std::string&,uint64_t)> get_;
  std::function<void(const std::string&,const std::string&,const std::string&)> done_;
  std::mutex mu_;
  std::filesystem::path dir_,path_;
  sw_order o_; bool on_=false,runs_=false; uint64_t at_=0;
  std::ofstream out_; std::unique_ptr<sum> sum_;
  std::map<std::string,std::pair<std::string,std::string>> was_;    // how the last ones ended: the server may not have heard
  std::thread th_; std::atomic<bool> stop_{false};
};
