#include "prog.hpp"
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
static int temp() {char t[]="/tmp/ci-pr-XXXXXX"; const int f=mkstemp(t); if (f>=0) {unlink(t); fcntl(f,F_SETFD,FD_CLOEXEC);} return f;}
static std::string end_of(int f,size_t most) {
  const off_t n=lseek(f,0,SEEK_END),from=n>(off_t)most?n-(off_t)most:0; std::string s((size_t)(n>0?n-from:0),'\0');
  const ssize_t k=s.empty()?0:pread(f,&s[0],s.size(),from); s.resize(k>0?(size_t)k:0); return s;
}
prog_res prog(const std::vector<std::string>&a,const std::vector<std::string>&env,int minutes,const std::atomic<bool>&stop,const std::function<void(const std::string&)>&said) {
  prog_res r; const int o=temp(),e=temp();
  if (o<0||e<0) {if (o>=0) close(o); if (e>=0) close(e); r.why="no temporary file"; return r;}
  std::vector<char*> av,ev; for (auto&x:a) av.push_back(const_cast<char*>(x.c_str())); av.push_back(nullptr);
  std::vector<std::string> es={"PATH=/usr/sbin:/usr/bin:/sbin:/bin","LC_ALL=C.UTF-8"}; es.insert(es.end(),env.begin(),env.end());
  for (auto&x:es) ev.push_back(&x[0]); ev.push_back(nullptr);
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0); posix_spawn_file_actions_adddup2(&fa,o,1); posix_spawn_file_actions_adddup2(&fa,e,2);
  posix_spawnattr_t at; posix_spawnattr_init(&at); posix_spawnattr_setflags(&at,POSIX_SPAWN_SETPGROUP); posix_spawnattr_setpgroup(&at,0);
  pid_t pid=0; const int rc=posix_spawn(&pid,av[0],&fa,&at,av.data(),ev.data());
  posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at);
  if (rc!=0) {close(o); close(e); r.why="it could not be started"; return r;}
  int st=0; bool over=false; std::string was;
  for (int i=0;i<minutes*600&&!stop&&!over;i++) {
    over=waitpid(pid,&st,WNOHANG)==pid; if (over) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (said&&i%10==9) if (const std::string s=end_of(e,2048);s!=was) {was=s; said(s);}
  }
  if (!over) {
    kill(-pid,SIGTERM);
    for (int i=0;i<50&&!over;i++) {std::this_thread::sleep_for(std::chrono::milliseconds(100)); over=waitpid(pid,&st,WNOHANG)==pid;}
    kill(-pid,SIGKILL); if (!over) waitpid(pid,&st,0);
    r.why=stop?"it was stopped":"it took longer than "+std::to_string(minutes)+" minutes";
  }
  r.code=WIFEXITED(st)?WEXITSTATUS(st):128+WTERMSIG(st); r.out=end_of(o,4*1024*1024); r.err=end_of(e,8192); close(o); close(e);
  return r;
}
bool only_admins(const std::string&file) {
  char b[PATH_MAX]; if (!realpath(file.c_str(),b)) return false;
  for (std::string p=b;;) {
    struct stat s{}; if (lstat(p.c_str(),&s)!=0||s.st_uid!=0||(s.st_mode&S_IWOTH)) return false;
#ifdef __APPLE__
    if ((s.st_mode&S_IWGRP)&&s.st_gid!=0&&s.st_gid!=80) return false;       // 80: admin, who may use sudo anyway
#else
    if ((s.st_mode&S_IWGRP)&&s.st_gid!=0) return false;
#endif
    if (p=="/") return true;
    const size_t c=p.rfind('/'); p=c?p.substr(0,c):"/";
  }
}
