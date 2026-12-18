// desktop notices on linux and macos. programs are started directly (posix_spawn, no shell),
// and text only ever travels as an argument, so nothing in it is run or interpreted
#include "desk.hpp"
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <vector>

extern char** environ;

namespace {
// starts args[0] (looked up in PATH) without waiting; false if it could not be started
bool spawn_bg(const std::vector<std::string>& args) {
  std::vector<char*> av;
  for (const auto& a:args) av.push_back(const_cast<char*>(a.c_str()));
  av.push_back(nullptr);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  posix_spawn_file_actions_addopen(&fa,1,"/dev/null",O_WRONLY,0);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  pid_t pid=0;
  int rc=posix_spawnp(&pid,av[0],&fa,nullptr,av.data(),environ);
  posix_spawn_file_actions_destroy(&fa);
  if (rc!=0) return false;
  std::thread([pid]{int st=0; waitpid(pid,&st,0);}).detach();   // no zombie left behind
  return true;
}
}

void desk_notify(const std::string& title,const std::string& text) {
  try {
#ifdef __APPLE__
    // "on run argv" takes the text as data, it is never part of the script itself
    spawn_bg({"osascript","-e","on run argv","-e",
      "display notification (item 2 of argv) with title (item 1 of argv)","-e","end run",title,text});
#else
    spawn_bg({"notify-send","--app-name=Computer Inspector",title,text});
#endif
  } catch (...) {}
}
