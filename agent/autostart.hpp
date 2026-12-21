#pragma once
#include "json.hpp"
#include <string>
#include <vector>
// starts the agent by itself when the student signs in (README "Starting by itself"). the server
// says whether, for all computers. it is entered for the account that sits here, without
// administrator rights: windows has its Run key, macos LaunchAgents, linux ~/.config/autostart
class Autostart {
public:
  // cannot: "", or the option that forbids it. args: this agent's own, without the program and secrets.
  // it is started with these, whatever the folder is then
  Autostart(std::string cannot,std::string keyfile,std::vector<std::string> args):cannot_(std::move(cannot)),key_(std::move(keyfile)),args_(std::move(args)) {}
  nlohmann::json set(bool on);               // {"on": it is entered, "why": "" or what is in the way}
  void keep_key();                           // after the key was written anew
private:
  std::string cannot_,key_;
  std::vector<std::string> args_;
  bool on_=false;
};
// only one agent for each key file: another one that is started says so and ends
class Single {
public:
  explicit Single(const std::string&keyfile);
  ~Single() {release();}
  bool wait(int ms);                         // false: somebody else still has it
  void release();
private:
  std::string name_;
#ifdef _WIN32
  void*h_=nullptr;
#else
  int fd_=-1;
#endif
};
void hide_console();                         // windows: no window that a student could close by accident
