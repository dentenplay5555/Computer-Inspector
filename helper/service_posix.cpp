#include "service.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <sstream>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char**environ;

namespace {
// runs a program of the system, no shell. its exit code; -1: not there, -2: not done in time.
// out: what it printed, errors too
int run(const std::vector<std::string>&args,std::string&out,int secs=25) {
  out.clear();
  std::vector<char*> av;
  for (auto&a:args) av.push_back(const_cast<char*>(a.c_str()));
  av.push_back(nullptr);
  std::vector<std::string> keep={"LC_ALL=C","SYSTEMD_PAGER=","SYSTEMD_COLORS=0"};
  std::vector<char*> ev;
  for (char**e=environ;*e;e++) {const std::string s=*e; if (s.rfind("LC_ALL=",0)!=0&&s.rfind("SYSTEMD_",0)!=0) ev.push_back(*e);}
  for (auto&k:keep) ev.push_back(const_cast<char*>(k.c_str()));
  ev.push_back(nullptr);
  int p[2];
  if (pipe(p)!=0) return -1;
  fcntl(p[0],F_SETFD,FD_CLOEXEC); fcntl(p[1],F_SETFD,FD_CLOEXEC);
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  posix_spawn_file_actions_adddup2(&fa,p[1],1);
  posix_spawn_file_actions_adddup2(&fa,p[1],2);
  pid_t pid=0;
  const int rc=posix_spawn(&pid,av[0],&fa,nullptr,av.data(),ev.data());
  posix_spawn_file_actions_destroy(&fa);
  close(p[1]);
  if (rc!=0) {close(p[0]); return -1;}
  const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(secs);
  bool late=false; char b[8192];
  while (true) {
    const auto left=std::chrono::duration_cast<std::chrono::milliseconds>(end-std::chrono::steady_clock::now()).count();
    if (left<=0) {late=true; break;}
    pollfd f{p[0],POLLIN,0};
    const int r=poll(&f,1,(int)std::min<long long>(left,1000));
    if (r<=0) continue;
    const ssize_t n=read(p[0],b,sizeof b);
    if (n<0&&errno==EINTR) continue;
    if (n<=0) break;
    if (out.size()<4*1024*1024) out.append(b,(size_t)n);
  }
  close(p[0]);
  if (late) kill(pid,SIGTERM);               // only the one that waits; the service goes on
  int st=0; while (waitpid(pid,&st,0)<0&&errno==EINTR) {}
  return late?-2:WIFEXITED(st)?WEXITSTATUS(st):1;
}
std::string first(const std::string&s) {     // the first line that says something
  std::istringstream i(s); std::string l;
  while (std::getline(i,l)) if (!l.empty()) return l.substr(0,180);
  return "";
}
bool plain(const std::string&s) {            // what a service can be called
  return !s.empty()&&s.size()<=200&&s[0]!='-'&&s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-@:\\")==std::string::npos;
}
const bool root=geteuid()==0;
}

#ifdef __APPLE__
static const char*const CTL="/bin/launchctl";
static std::string domain() {return root?"system":"gui/"+std::to_string(geteuid());}
static std::map<std::string,std::string> plists() {   // label -> file
  std::map<std::string,std::string> m;
  const char*h=std::getenv("HOME");
  std::error_code e;
  for (auto&x:std::filesystem::directory_iterator(root?"/Library/LaunchDaemons":std::string(h?h:"")+"/Library/LaunchAgents",e)) {
    if (x.path().extension()!=".plist") continue;
    std::string l;
    if (run({"/usr/bin/plutil","-extract","Label","raw","-o","-",x.path().string()},l,5)!=0) continue;
    while (!l.empty()&&l.back()=='\n') l.pop_back();
    if (plain(l)) m[l]=x.path().string();
  }
  return m;
}
static bool keep(const std::string&id) {return id=="computer-inspector-helper";}
std::vector<service> service_list(std::string&why) {
  std::vector<service> v; std::string o;
  if (run({CTL,"print",domain()},o)!=0) {why="launchctl did not answer"; return v;}
  std::map<std::string,std::pair<int,std::string>> is;       // label -> pid, last exit code
  std::map<std::string,bool> off;
  std::istringstream i(o); bool in=false;
  for (std::string l;std::getline(i,l);) {
    if (l=="\tservices = {") in=true;
    else if (l=="\t}") in=false;
    else if (in) {std::istringstream w(l); int pid=0; std::string st,id; if (w>>pid>>st>>id) is[id]={pid,st};}
  }
  run({CTL,"print-disabled",domain()},o);
  std::istringstream d(o);
  for (std::string l;std::getline(d,l);) {
    const size_t a=l.find('"'),b=l.find('"',a+1);
    if (b!=std::string::npos) off[l.substr(a+1,b-a-1)]=l.find("disabled",b)!=std::string::npos||l.find("true",b)!=std::string::npos;
  }
  for (auto&[id,file]:plists()) {
    auto x=is.find(id);
    v.push_back({id,id,x!=is.end()&&x->second.first>0?"on":"off",off.count(id)&&off[id]?"off":"auto",keep(id)});
  }
  return v;
}
std::string service_do(const std::string&id,const std::string&what) {
  if (keep(id)&&what!="start"&&what!="auto") return "it has to keep running";
  const auto ps=plists(); auto f=ps.find(id);
  if (f==ps.end()) return "unknown service";
  const std::string at=domain()+"/"+id; std::string o;
  if (what=="manual") return "macOS has no such setting";
  int rc;
  if (what=="auto"||what=="off") rc=run({CTL,what=="auto"?"enable":"disable",at},o);
  else {
    const bool there=run({CTL,"print",at},o)==0;
    if (what=="stop") {
      if (!there) return "";
      rc=run({CTL,"bootout",at},o);          // only ending it would make launchd start it again
      if (rc==36) rc=0;                      // "in progress"
      for (int i=0;i<40&&rc==0&&run({CTL,"print",at},o)==0;i++) usleep(250000);
    } else {
      rc=there?0:run({CTL,"bootstrap",domain(),f->second},o);
      if (rc==0) rc=what=="restart"&&there?run({CTL,"kickstart","-k",at},o):run({CTL,"kickstart",at},o);
    }
  }
  return rc==0?"":rc==-2?"still working on it":o.find("not permitted")!=std::string::npos||o.find("rivilege")!=std::string::npos?"no permission":first(o).empty()?"failed":first(o);
}
#else
static std::vector<std::string> ctl(std::vector<std::string> a) {
  std::vector<std::string> v={access("/usr/bin/systemctl",X_OK)==0?"/usr/bin/systemctl":"/bin/systemctl","--no-ask-password","--no-pager"};
  if (!root) v.push_back("--user");
  v.insert(v.end(),a.begin(),a.end());
  return v;
}
static bool keep(const std::string&id) {
  for (const char*k:{"systemd-","dbus","user@","user-runtime-dir@","getty@","NetworkManager","wpa_supplicant","iwd","dhcpcd","connman","networking","ifup@","netctl","polkit","computer-inspector-helper"})
    if (id.rfind(k,0)==0) return true;
  return false;
}
std::vector<service> service_list(std::string&why) {
  std::vector<service> v; std::string o;
  const int rc=run(ctl({"show","--type=service","--all","-p","Id,Description,LoadState,ActiveState,UnitFileState","*"}),o);
  if (rc!=0) {why=rc==-1?"needs systemd":"systemd did not answer"; return v;}
  std::map<std::string,service> m; std::map<std::string,std::string> x;
  auto start=[](const std::string&s)->std::string {return s.rfind("enabled",0)==0?"auto":s=="disabled"?"manual":s.rfind("masked",0)==0?"off":"";};
  auto put=[&]{
    const std::string id=x["Id"];
    if (id.size()>8&&id.compare(id.size()-8,8,".service")==0&&x["LoadState"]!="not-found") {
      const std::string n=id.substr(0,id.size()-8),a=x["ActiveState"];
      m[n]={n,x["Description"]==id?n:x["Description"],a=="active"||a=="reloading"?"on":a=="failed"?"failed":a=="inactive"?"off":"busy",start(x["UnitFileState"]),keep(n)};
    }
    x.clear();
  };
  auto read=[&]{
    std::istringstream i(o);
    for (std::string l;std::getline(i,l);) {
      if (l.empty()) {put(); continue;}
      const size_t e=l.find('='); if (e!=std::string::npos) x[l.substr(0,e)]=l.substr(e+1);
    }
    put();
  };
  read();
  // installed, but not loaded now
  if (run(ctl({"list-unit-files","--type=service","--no-legend","--plain"}),o)==0) {
    std::istringstream u(o);
    std::vector<std::string> more={"show","-p","Id,Description,LoadState,ActiveState,UnitFileState","--"};
    for (std::string l;std::getline(u,l);) {
      std::istringstream w(l); std::string id,st; w>>id>>st;
      if (id.size()<9||id.compare(id.size()-9,9,"@.service")==0||st=="alias") continue;
      const std::string n=id.substr(0,id.size()-8);
      if (!m.count(n)) {m[n]={n,n,"off",start(st),keep(n)}; more.push_back(id);}
    }
    if (more.size()>4&&run(ctl(more),o)==0) read();      // their descriptions
  }
  for (auto&[n,s]:m) v.push_back(s);
  return v;
}
std::string service_do(const std::string&id,const std::string&what) {
  if (!plain(id)) return "unknown service";
  if (keep(id)&&what!="start"&&what!="auto") return "it has to keep running";
  const std::string u=id+".service"; std::string o;
  if (run(ctl({"show","-p","LoadState","--value",u}),o)!=0||first(o)=="not-found") return "unknown service";
  const bool masked=first(o)=="masked";
  int rc=0;
  if (what=="auto"||what=="manual") {
    if (masked) rc=run(ctl({"unmask",u}),o);
    if (rc==0) rc=run(ctl({what=="auto"?"enable":"disable",u}),o);
    if (rc==0&&what=="auto"&&o.find("no installation config")!=std::string::npos) return "it has no such setting, others start it";
  } else if (what=="off") {
    run(ctl({"disable",u}),o);
    rc=run(ctl({"mask",u}),o);
  } else rc=run(ctl({what,u}),o);
  if (rc==0) return "";
  if (rc==-2) return "still working on it";
  for (const char*k:{"ccess denied","uthentication","ermission denied"}) if (o.find(k)!=std::string::npos) return "no permission";
  if (masked&&what!="off") return "it is switched off";
  return first(o).empty()?"failed":first(o);
}
#endif
