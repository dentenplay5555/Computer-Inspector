#include "term.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <mutex>
#include <set>
#include <thread>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <util.h>
#include <utmpx.h>
static const unsigned FIRST_UID=500;
#else
#include <pty.h>
#include <utmpx.h>
static const unsigned FIRST_UID=1000;
#endif

static std::vector<gid_t> groups_of(const passwd&p) {
  int n=64;
#ifdef __APPLE__
  std::vector<int> g(n);
  getgrouplist(p.pw_name,(int)p.pw_gid,g.data(),&n);
#else
  std::vector<gid_t> g(n);
  if (getgrouplist(p.pw_name,p.pw_gid,g.data(),&n)<0) {g.resize(n); getgrouplist(p.pw_name,p.pw_gid,g.data(),&n);}
#endif
  return std::vector<gid_t>(g.begin(),g.begin()+std::min<size_t>(g.size(),(size_t)std::max(n,0)));
}
static bool is_admin(const passwd&p) {
  if (!p.pw_uid) return true;
  const std::vector<gid_t> g=groups_of(p);
  for (const char*n:{"sudo","wheel","admin"}) {
    const group*x=getgrnam(n);
    if (x&&x->gr_gid&&std::find(g.begin(),g.end(),x->gr_gid)!=g.end()) return true;
  }
  return false;
}
static bool can_login(const passwd&p) {
  const std::string s=p.pw_shell?p.pw_shell:"";
  return !s.empty()&&s.find("nologin")==std::string::npos&&s.rfind("/false")==std::string::npos&&access(s.c_str(),X_OK)==0;
}
static std::mutex pwm;                       // getpwent and friends share one buffer

std::vector<account> term_accounts() {
  std::lock_guard<std::mutex> lock(pwm);
  std::set<std::string> in;
  setutxent();
  while (utmpx*u=getutxent()) if (u->ut_type==USER_PROCESS) in.insert(std::string(u->ut_user,strnlen(u->ut_user,sizeof u->ut_user)));
  endutxent();
  std::vector<passwd> ps; std::vector<account> v; std::set<std::string> have;
  setpwent();
  while (passwd*p=getpwent()) {
    if (geteuid()!=0&&p->pw_uid!=geteuid()) continue;
    if (p->pw_uid&&(p->pw_uid<FIRST_UID||p->pw_uid>=60000)) continue;
    if (can_login(*p)&&p->pw_name[0]!='_'&&have.insert(p->pw_name).second) v.push_back({p->pw_name,false,in.count(p->pw_name)>0});
  }
  endpwent();
  for (auto&a:v) if (passwd*p=getpwnam(a.name.c_str())) {passwd c=*p; a.admin=is_admin(c);}
  std::stable_sort(v.begin(),v.end(),[](const account&a,const account&b){
    auto k=[](const account&x){return x.name=="root"?0:x.admin?1:2;}; return k(a)<k(b);});
  if (v.size()>200) v.resize(200);
  return v;
}

namespace {
class pty:public Term {
public:
  pty(int fd,pid_t pid):fd_(fd),pid_(pid) {}
  ~pty() override {
    end();
    if (!gone_) {
      for (int i=0;i<20&&!reap();i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
      if (!gone_) {::kill(-pid_,SIGKILL); ::kill(pid_,SIGKILL); waitpid(pid_,nullptr,0);}
    }
    ::close(fd_);
  }
  size_t read(char*b,size_t n) override {
    while (true) {
      pollfd p{fd_,POLLIN,0};
      const int r=::poll(&p,1,200);
      if (over_) return 0;
      if (r>0) {
        const ssize_t k=::read(fd_,b,n);
        if (k>0) return (size_t)k;
        if (k<0&&(errno==EINTR||errno==EAGAIN)) continue;
        return 0;                            // linux: EIO once nothing has it open any more
      }
      if (r==0&&reap()) return 0;            // the shell ended, but something it started holds on
    }
  }
  void write(const std::string&s) override {
    size_t at=0;
    for (int tries=0;at<s.size()&&tries<40&&!over_;) {
      const ssize_t k=::write(fd_,s.data()+at,s.size()-at);
      if (k>0) {at+=(size_t)k; tries=0; continue;}
      if (k<0&&errno!=EAGAIN&&errno!=EINTR) return;
      pollfd p{fd_,POLLOUT,0}; ::poll(&p,1,50); tries++;      // 2 s without being read: dropped
    }
  }
  void size(int c,int r) override {winsize w{}; w.ws_col=(unsigned short)c; w.ws_row=(unsigned short)r; ioctl(fd_,TIOCSWINSZ,&w);}
  void end() override {
    if (over_.exchange(true)) return;
    const pid_t front=tcgetpgrp(fd_);        // what runs in front, when that is not the shell
    if (front>1&&front!=pid_) ::kill(-front,SIGHUP);
    if (!gone_) ::kill(-pid_,SIGHUP);
  }
private:
  bool reap() {if (!gone_&&waitpid(pid_,nullptr,WNOHANG)==pid_) gone_=true; return gone_;}
  int fd_; pid_t pid_;
  std::atomic<bool> over_{false},gone_{false};
};
}

std::unique_ptr<Term> term_open(const std::string&name,int cols,int rows,std::string&why) {
  std::string home,shell; uid_t uid; gid_t gid; std::vector<gid_t> gs;
  {
    bool known=false;
    for (auto&a:term_accounts()) known=known||a.name==name;
    std::lock_guard<std::mutex> lock(pwm);
    const passwd*p=known?getpwnam(name.c_str()):nullptr;
    if (!p) {why="unknown account"; return nullptr;}
    const passwd c=*p;
    home=c.pw_dir; shell=c.pw_shell; uid=c.pw_uid; gid=c.pw_gid; gs=groups_of(c);
  }
#ifdef __APPLE__
  if (gs.size()>16) gs.resize(16);
#endif
  // everything is made before the fork: after it only plain system calls are safe
  const std::string arg0="-"+shell.substr(shell.rfind('/')+1);
  std::vector<std::string> env={"HOME="+home,"USER="+name,"LOGNAME="+name,"SHELL="+shell,"TERM=xterm-256color","COLORTERM=truecolor",
                                uid?"PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin":"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"};
  const char*lang=getenv("LANG");
#ifdef __APPLE__
  env.push_back(std::string("LANG=")+(lang&&*lang?lang:"en_US.UTF-8"));
#else
  env.push_back(std::string("LANG=")+(lang&&*lang?lang:"C.UTF-8"));
#endif
  std::vector<char*> ep; for (auto&e:env) ep.push_back(&e[0]); ep.push_back(nullptr);
  char*av[]={const_cast<char*>(arg0.c_str()),nullptr};
  winsize w{}; w.ws_col=(unsigned short)cols; w.ws_row=(unsigned short)rows;
  const bool full=geteuid()==0;
  int fd=-1;
  const pid_t pid=forkpty(&fd,nullptr,nullptr,&w);
  if (pid<0) {why=std::strerror(errno); return nullptr;}
  if (!pid) {
    for (int i=3;i<4096;i++) ::close(i);     // above all the connection to the server
    for (int s:{SIGINT,SIGTERM,SIGHUP,SIGPIPE,SIGCHLD,SIGQUIT}) std::signal(s,SIG_DFL);
    sigset_t none; sigemptyset(&none); sigprocmask(SIG_SETMASK,&none,nullptr);
    if (full&&(setgroups((int)gs.size(),gs.data())!=0||setgid(gid)!=0||setuid(uid)!=0)) _exit(126);
    if (full&&uid&&setuid(0)==0) _exit(126); // must not be able to go back
    if (chdir(home.c_str())!=0&&chdir("/")!=0) _exit(126);
    execve(shell.c_str(),av,ep.data());
    _exit(127);
  }
  fcntl(fd,F_SETFD,FD_CLOEXEC);
  fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK);
  return std::make_unique<pty>(fd,pid);
}
