// installed programs on linux (.desktop files) and macos (.app). started directly, no shell
#include "launch.hpp"
#include "trash.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char** environ;

namespace {
std::string env(const char*n,const std::string&or_else) {const char*v=std::getenv(n); return v&&*v?v:or_else;}
bool ends(const std::string&s,const std::string&e) {return s.size()>e.size()&&s.compare(s.size()-e.size(),e.size(),e)==0;}
std::vector<std::string> names_in(const std::string&dir) {
  std::vector<std::string> v;
  if (DIR*d=opendir(dir.c_str())) {
    while (dirent*e=readdir(d)) if (e->d_name[0]!='.') v.push_back(e->d_name);
    closedir(d);
  }
  std::sort(v.begin(),v.end());
  return v;
}
// exit code of a program that only passes the start on; -1 not there, -2 still busy after 3 s
int start(const std::vector<std::string>&args) {
  std::vector<char*> av;
  for (auto&a:args) av.push_back(const_cast<char*>(a.c_str()));
  av.push_back(nullptr);
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  posix_spawn_file_actions_addopen(&fa,1,"/dev/null",O_WRONLY,0);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  posix_spawnattr_t at; posix_spawnattr_init(&at);
#ifdef POSIX_SPAWN_SETSID
  posix_spawnattr_setflags(&at,POSIX_SPAWN_SETSID);   // ctrl+c in the agent's terminal is not for it
#endif
  pid_t pid=0;
  const int rc=posix_spawnp(&pid,av[0],&fa,&at,av.data(),environ);
  posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at);
  if (rc!=0) return -1;
  int st=0;
  for (int i=0;i<60;i++) {
    if (waitpid(pid,&st,WNOHANG)==pid) return WIFEXITED(st)?WEXITSTATUS(st):1;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  std::thread([pid]{int s=0; waitpid(pid,&s,0);}).detach();
  return -2;
}
#ifndef __APPLE__
// the name of a .desktop file, "" when menus do not show it
std::string entry(const std::string&path) {
  std::ifstream f(path);
  std::string l,name; bool in=false,app=false,exec=false;
  for (int n=0;n<2000&&std::getline(f,l);n++) {
    if (!l.empty()&&l[0]=='[') {if (in) break; in=l.rfind("[Desktop Entry]",0)==0; continue;}
    const size_t q=l.find('=');
    if (!in||q==std::string::npos) continue;
    const std::string k=l.substr(0,l.find_last_not_of(' ',q-(q?1:0))+1); std::string v=l.substr(q+1);
    v.erase(0,v.find_first_not_of(' ')==std::string::npos?v.size():v.find_first_not_of(' '));
    if (k=="Name") name=v;
    else if (k=="Type") app=v=="Application";
    else if (k=="Exec") exec=!v.empty();
    else if ((k=="NoDisplay"||k=="Hidden")&&v=="true") return "";
  }
  return app&&exec?name:std::string();
}
#endif
}

std::vector<inst_app> installed_apps() {
  std::vector<inst_app> v;
  const std::string home=env("HOME","");
#ifdef __APPLE__
  for (const std::string&d:{std::string("/Applications"),std::string("/System/Applications"),home+"/Applications"})
    for (auto&n:names_in(d)) {
      if (ends(n,".app")) {v.push_back({n.substr(0,n.size()-4),d+"/"+n}); continue;}
      for (auto&m:names_in(d+"/"+n)) if (ends(m,".app")) v.push_back({m.substr(0,m.size()-4),d+"/"+n+"/"+m});   // Utilities and other folders
    }
#else
  std::vector<std::string> dirs={env("XDG_DATA_HOME",home+"/.local/share")};
  std::stringstream ss(env("XDG_DATA_DIRS","/usr/local/share:/usr/share"));
  for (std::string d;std::getline(ss,d,':');) if (!d.empty()) dirs.push_back(d);
  dirs.push_back(home+"/.local/share/flatpak/exports/share"); dirs.push_back("/var/lib/flatpak/exports/share");
  std::set<std::string> seen;                // the first one counts, also when it hides the program
  for (auto&d:dirs) for (auto&n:names_in(d+"/applications")) {
    if (!ends(n,".desktop")||!seen.insert(n).second) continue;
    const std::string path=d+"/applications/"+n,name=entry(path);
    if (!name.empty()) v.push_back({name,path});
  }
#endif
  return v;
}

std::string launch_app(const std::string&key,std::string&name,bool&waits) {
  if (geteuid()==0) return "the agent runs as root, so the program would too";
  const auto v=installed_apps();
  auto i=std::find_if(v.begin(),v.end(),[&](const inst_app&a){return a.key==key;});
  if (i==v.end()) return "not installed any more";
  name=i->name;
#ifdef __APPLE__
  const int rc=start({"/usr/bin/open",key});
#else
  const int rc=start({"gio","launch",key});  // knows terminals, d-bus and the rules of .desktop files
  if (rc==-1||rc==127) return "gio is missing (it comes with glib)";
#endif
  waits=rc==-2;
  return rc==0||waits?"":"the system could not start it";
}

mark_done run_line(const std::string&line) {
  mark_done d;
  if (geteuid()==0) {d.why="the agent runs as root, so the program would too"; return d;}
  char path[]="/tmp/ci-run-XXXXXX"; const int f=mkstemp(path);
  if (f<0) {d.why="no temporary file"; return d;}
  unlink(path); fcntl(f,F_SETFD,FD_CLOEXEC);  // gone with the last program that has it open
  std::string l=line; char sh[]="/bin/sh",c[]="-c"; char*av[]={sh,c,&l[0],nullptr};
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  posix_spawn_file_actions_adddup2(&fa,f,1); posix_spawn_file_actions_adddup2(&fa,f,2);
  posix_spawnattr_t at; posix_spawnattr_init(&at);
#ifdef POSIX_SPAWN_SETSID
  posix_spawnattr_setflags(&at,POSIX_SPAWN_SETSID);
#endif
  pid_t pid=0; const int rc=posix_spawn(&pid,sh,&fa,&at,av,environ);
  posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at);
  if (rc!=0) {close(f); d.why="the system could not start it"; return d;}
  int st=0; d.waits=true;
  for (int i=0;i<50&&d.waits;i++) {if (waitpid(pid,&st,WNOHANG)==pid) d.waits=false; else std::this_thread::sleep_for(std::chrono::milliseconds(50));}
  if (d.waits) std::thread([pid]{int s=0; waitpid(pid,&s,0);}).detach();
  else d.code=WIFEXITED(st)?WEXITSTATUS(st):128+WTERMSIG(st);
  const off_t n=lseek(f,0,SEEK_END); char b[2000];
  const ssize_t k=pread(f,b,sizeof b,n>(off_t)sizeof b?n-(off_t)sizeof b:0);
  int from=0; while (n>(off_t)sizeof b&&from<3&&from<k&&(b[from]&0xC0)==0x80) from++;      // cut in a letter
  if (k>0) d.say.assign(b+from,(size_t)(k-from));
  close(f);
  return d;
}

bool open_url(const std::string&url) {
  if (geteuid()==0) return false;
  std::thread([url]{
#ifdef __APPLE__
    start({"open",url});
#else
    start({"xdg-open",url});
#endif
  }).detach();
  return true;
}
std::string ask_close(const std::vector<proc>&v) {
#ifdef __APPLE__
  bool any=false;
  for (auto&p:v) any=mac_quit(p.pid)||any;
  if (any) return "";
#endif
  std::string why;
  for (auto&p:v) if (kill(p.pid,SIGTERM)!=0&&errno!=ESRCH) why="the system did not allow it";
  return why;
}
#ifndef __APPLE__
std::string to_trash(const std::string&path) {
  const int rc=start({"gio","trash","--",path});
  return rc==0?"":rc==-1||rc==127?"gio is missing (it comes with glib)":rc==-2?"still being moved to the trash":"could not be moved to the trash";
}
#endif
