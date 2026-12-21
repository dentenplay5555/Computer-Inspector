// linux: pacman, apt, dnf or zypper. macos: installer, for .pkg files
#include "install.hpp"
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
namespace fs=std::filesystem;
namespace {
#ifndef __APPLE__
const char*const PATHS[]={"/usr/bin/","/usr/sbin/","/bin/","/sbin/"};
std::string tool(const std::string&n) {for (const char*p:PATHS) if (access((p+n).c_str(),X_OK)==0) return p+n; return "";}
#endif
// "" or why not
std::string run(const std::vector<std::string>&a,const std::atomic<bool>&stop) {
  char tmp[]="/tmp/ci-sw-XXXXXX"; const int f=mkstemp(tmp);
  if (f<0) return "no temporary file";
  unlink(tmp); fcntl(f,F_SETFD,FD_CLOEXEC);
  std::vector<char*> av; for (auto&x:a) av.push_back(const_cast<char*>(x.c_str())); av.push_back(nullptr);
  char*env[]={(char*)"PATH=/usr/sbin:/usr/bin:/sbin:/bin",(char*)"HOME=/root",(char*)"LC_ALL=C.UTF-8",(char*)"DEBIAN_FRONTEND=noninteractive",nullptr};
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  posix_spawn_file_actions_adddup2(&fa,f,1); posix_spawn_file_actions_adddup2(&fa,f,2);
  posix_spawnattr_t at; posix_spawnattr_init(&at);
  posix_spawnattr_setflags(&at,POSIX_SPAWN_SETPGROUP); posix_spawnattr_setpgroup(&at,0);
  pid_t pid=0; const int rc=posix_spawn(&pid,av[0],&fa,&at,av.data(),env);
  posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at);
  if (rc!=0) {close(f); return "it could not be started";}
  int st=0; bool over=false,late=false;
  for (int i=0;i<30*60*5&&!stop&&!over;i++) {over=waitpid(pid,&st,WNOHANG)==pid; if (!over) std::this_thread::sleep_for(std::chrono::milliseconds(200));}
  if (!over&&!stop) {late=true; kill(-pid,SIGTERM); std::this_thread::sleep_for(std::chrono::seconds(5)); kill(-pid,SIGKILL); waitpid(pid,&st,0);}
  std::string s; char b[4096]; const off_t n=lseek(f,0,SEEK_END);
  const ssize_t k=pread(f,b,sizeof b,n>(off_t)sizeof b?n-(off_t)sizeof b:0);
  if (k>0) s.assign(b,(size_t)k);
  close(f);
  if (late) return "it took longer than 30 minutes";
  if (over&&WIFEXITED(st)&&WEXITSTATUS(st)==0) return "";
  s=sw_tail(s);
  return s.empty()?"it ended with code "+std::to_string(WIFEXITED(st)?WEXITSTATUS(st):128+WTERMSIG(st)):s;
}
bool ends(const std::string&s,const std::string&e) {return s.size()>e.size()&&s.compare(s.size()-e.size(),e.size(),e)==0;}
}
std::string sw_do(const sw_order&o,const fs::path&file,const std::atomic<bool>&stop,std::string&) {
  if (geteuid()!=0) return "the helper has no full rights";
#ifdef __APPLE__
  if (o.op=="remove"||o.kind!="file") return "not possible on macOS";
  if (!ends(file.string(),".pkg")) return "this file is not for this system";
  return run({"/usr/sbin/installer","-pkg",file.string(),"-target","/"},stop);
#else
  const std::string pac=tool("pacman"),apt=tool("apt-get"),dnf=tool("dnf"),zyp=tool("zypper"),f=file.string();
  if (o.kind!="file"&&!sw_name_ok(o.what)) return "not a package name";
  if (o.op=="remove") {
    // each of these refuses when something else still needs it
    if (o.kind=="file") return "not possible";
    if (!pac.empty()) return run({pac,"-R","--noconfirm",o.what},stop);
    if (!apt.empty()) return run({tool("dpkg"),"-r",o.what},stop);
    if (!tool("rpm").empty()) return run({tool("rpm"),"-e",o.what},stop);
    return "no package manager was found";
  }
  if (o.kind=="file") {
    if (ends(f,".deb")&&!apt.empty()) return run({apt,"install","-y",f},stop);
    if (ends(f,".rpm")&&!dnf.empty()) return run({dnf,"install","-y",f},stop);
    if (ends(f,".rpm")&&!zyp.empty()) return run({zyp,"--non-interactive","install",f},stop);
    if (f.find(".pkg.tar")!=std::string::npos&&!pac.empty()) return run({pac,"-U","--noconfirm",f},stop);
    return "this file is not for this system";
  }
  if (!pac.empty()) return run({pac,"-S","--noconfirm","--needed",o.what},stop);
  if (!apt.empty()) return run({apt,"install","-y",o.what},stop);
  if (!dnf.empty()) return run({dnf,"install","-y",o.what},stop);
  if (!zyp.empty()) return run({zyp,"--non-interactive","install",o.what},stop);
  return "no package manager was found";
#endif
}
