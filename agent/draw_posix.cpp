// drawing on macos and linux is a process of its own, like the lock (lock_posix.cpp): this same
// program, started with --draw-window and the monitor. it says "ok" or "no <why>", then reads
// the lines (draw.hpp), and closes when its input is closed
#include "draw.hpp"
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char** environ;

namespace {
std::mutex mu;                               // guards all of this
pid_t pid=0;                                 // 0: not running
std::string on_id;                           // the monitor it is on
int to=-1;

bool own_pipe(int p[2]) {
  if (pipe(p)!=0) return false;
  for (int i=0;i<2;i++) fcntl(p[i],F_SETFD,FD_CLOEXEC);
  return true;
}
bool gone() {
  int st=0;
  if (!pid||waitpid(pid,&st,WNOHANG)==0) return !pid;
  if (to>=0) close(to);
  to=-1; pid=0;
  return true;
}
void stop() {
  if (gone()) return;
  close(to);
  to=-1;
  for (int i=0;i<100&&!gone();i++) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (!pid) return;
  kill(pid,SIGKILL);                         // it hangs
  waitpid(pid,nullptr,0);
  pid=0;
}
}

std::string draw_on(const screen_info& s) {
  std::lock_guard<std::mutex> l(mu);
  if (!gone()) {
    if (on_id==s.id) return "";
    stop();
  }
  std::vector<char> self;
#ifdef __APPLE__
  uint32_t n=0;
  _NSGetExecutablePath(nullptr,&n);
  self.resize(n+1);
  if (_NSGetExecutablePath(self.data(),&n)!=0) return "error";
#else
  const char me[]="/proc/self/exe";
  self.assign(me,me+sizeof me);
#endif
  int in[2],out[2];
  if (!own_pipe(in)) return "error";
  if (!own_pipe(out)) {close(in[0]); close(in[1]); return "error";}
#ifdef __APPLE__
  fcntl(in[1],F_SETNOSIGPIPE,1);
#endif
  fcntl(in[1],F_SETFL,O_NONBLOCK);           // a window that hangs must not hold up the agent
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa,in[0],0);
  posix_spawn_file_actions_adddup2(&fa,out[1],1);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  posix_spawnattr_t at;
  posix_spawnattr_init(&at);
  posix_spawnattr_setflags(&at,POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&at,0);
  std::string a[]={"agent","--draw-window",s.id,std::to_string(s.x),std::to_string(s.y),std::to_string(s.w),std::to_string(s.h)};
  char* av[]={a[0].data(),a[1].data(),a[2].data(),a[3].data(),a[4].data(),a[5].data(),a[6].data(),nullptr};
  pid_t p=0;
  const int rc=posix_spawn(&p,self.data(),&fa,&at,av,environ);
  posix_spawnattr_destroy(&at);
  posix_spawn_file_actions_destroy(&fa);
  close(in[0]); close(out[1]);
  if (rc!=0) {close(in[1]); close(out[0]); return "cannot start the drawing window";}
  pid=p; to=in[1]; on_id=s.id;
  std::string ans;
  const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(3);
  while (ans.find('\n')==std::string::npos) {
    const auto left=std::chrono::duration_cast<std::chrono::milliseconds>(end-std::chrono::steady_clock::now()).count();
    pollfd f{out[0],POLLIN,0};
    const int r=left>0?poll(&f,1,(int)left):0;
    if (r<0&&errno==EINTR) continue;
    char b[256];
    const ssize_t k=r>0?read(out[0],b,sizeof b):0;
    if (k<=0) break;
    ans.append(b,(size_t)k);
  }
  close(out[0]);
  if (ans.rfind("ok",0)==0) return "";
  stop();
  if (ans.rfind("no ",0)==0) return ans.substr(3,ans.find('\n')-3);
  return "the drawing window does not answer";
}
void draw_line(const std::string& line) {
  std::lock_guard<std::mutex> l(mu);
  if (gone()) return;
  const std::string s=line+"\n";
#ifndef __APPLE__
  sigset_t pipe_only,old;
  sigemptyset(&pipe_only); sigaddset(&pipe_only,SIGPIPE);
  pthread_sigmask(SIG_BLOCK,&pipe_only,&old);
#endif
  const bool lost=write(to,s.data(),s.size())<0&&errno==EPIPE;
#ifndef __APPLE__
  if (lost) {const timespec now{0,0}; sigtimedwait(&pipe_only,nullptr,&now);}
  pthread_sigmask(SIG_SETMASK,&old,nullptr);
#endif
  (void)lost;                                // full (it hangs): that piece is lost; gone: noticed next time
}
void draw_off() {
  std::lock_guard<std::mutex> l(mu);
  stop();
}
bool draw_is_on() {
  std::lock_guard<std::mutex> l(mu);
  return !gone();
}
