// running programs on linux (/proc) and macos (libproc): only those of the agent's own user
#include "block.hpp"
#include "common/apps.hpp"
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#else
#include <dirent.h>
#include <fstream>
#include <sys/stat.h>
#endif

namespace {
std::string base(const std::string&p) {size_t c=p.rfind('/'); return c==std::string::npos?p:p.substr(c+1);}
bool sys_path(const std::string&p) {
  if (p.empty()) return true;
  for (const char*d:{"/System/","/usr/","/bin/","/sbin/","/lib/","/lib64/","/nix/store/"}) if (p.rfind(d,0)==0) return p.rfind("/usr/local/",0)!=0;
  return false;
}
#ifdef __APPLE__
// the outermost .app: a browser's helpers belong to the browser
std::string bundle(const std::string&p) {
  size_t e=p.find(".app/");
  return e==std::string::npos?std::string():base(p.substr(0,e));
}
#endif
}

int own_pid() {return (int)getpid();}

// false: gone, or not this user's
static bool look(int pid,proc&p) {
  p.pid=pid;
#ifdef __APPLE__
  char b[PROC_PIDPATHINFO_MAXSIZE];
  if (proc_pidpath(pid,b,sizeof b)<=0) return false;
  proc_bsdinfo f{};
  p.path=b;
  if (proc_pidinfo(pid,PROC_PIDTBSDINFO,0,&f,sizeof f)==(int)sizeof f) p.ppid=(int)f.pbi_ppid;
  const std::string app=bundle(p.path);
  p.name=app.empty()?base(p.path):app;
  p.also.push_back(base(p.path));
#else
  struct stat st;
  const std::string at="/proc/"+std::to_string(pid);
  if (stat(at.c_str(),&st)!=0||st.st_uid!=getuid()) return false;
  char b[4096];
  ssize_t n=readlink((at+"/exe").c_str(),b,sizeof b);
  if (n>0) p.path.assign(b,(size_t)n);
  if (p.path.size()>10&&p.path.compare(p.path.size()-10,10," (deleted)")==0) p.path.resize(p.path.size()-10);
  // "pid (name) state ppid ...": the name may hold spaces and brackets itself
  std::ifstream f(at+"/stat");
  std::string s; std::getline(f,s);
  size_t o=s.find('('),c=s.rfind(')');
  if (o==std::string::npos||c==std::string::npos||c+4>=s.size()) return false;
  if (s[c+2]=='Z') return false;             // ended already, its parent has not noticed
  const std::string comm=s.substr(o+1,c-o-1);
  p.ppid=std::atoi(s.c_str()+c+4);
  p.name=p.path.empty()?comm:base(p.path);
  p.also.push_back(comm);                    // scripts and wrapped programs go by this one
#endif
  p.system=sys_path(p.path);
  return true;
}
proc proc_of(int pid) {proc p; if (!look(pid,p)) p=proc{}; p.pid=pid; return p;}
std::vector<proc> proc_list(const std::set<std::string>&) {
  std::vector<proc> v;
#ifdef __APPLE__
  std::vector<pid_t> ids(8192);
  int n=proc_listpids(PROC_UID_ONLY,getuid(),ids.data(),(int)(ids.size()*sizeof(pid_t)))/(int)sizeof(pid_t);
  for (int i=0;i<n;i++) {proc p; if (ids[i]>1&&look(ids[i],p)) v.push_back(std::move(p));}
#else
  DIR*d=opendir("/proc");
  if (!d) return v;
  while (dirent*e=readdir(d)) {const int pid=std::atoi(e->d_name); proc p; if (pid>1&&look(pid,p)) v.push_back(std::move(p));}
  closedir(d);
#endif
  return v;
}

std::string proc_end(const proc&p,bool again) {
  if (kill(p.pid,again?SIGKILL:SIGTERM)==0||errno==ESRCH) return "";
  return "the system did not allow it";
}

std::vector<open_app> open_apps() {
  std::set<std::string> s;
  for (auto&p:proc_list({})) {
#ifdef __APPLE__
    // apps with a bundle, without the system's own background ones
    if (p.path.find(".app/")==std::string::npos||p.path.rfind("/System/Library/",0)==0||p.path.rfind("/Library/",0)==0||p.path.rfind("/usr/",0)==0) continue;
#else
    if (p.path.empty()||p.path.find("/lib/")!=std::string::npos||p.path.find("/libexec/")!=std::string::npos) continue;
#endif
    if (p.pid!=own_pid()&&!(p.system&&apps::system_name(apps::norm(p.name)))) s.insert(p.name);
  }
  std::vector<open_app> v;
  for (auto&n:s) v.push_back({n,""});
  return v;
}
