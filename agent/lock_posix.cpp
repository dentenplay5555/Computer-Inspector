// the classroom lock on macos and linux is a process of its own: this same program, started
// with --lock-window and the teacher's words. it says "ok" or "no <why>" when it knows, is told "teacher 1" or
// "teacher 0", and takes the cover away when its input is closed. so a computer is never left
// locked by an agent that crashed or was stopped
#include "lock.hpp"
#include <atomic>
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
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char** environ;

namespace {
std::mutex mu;                               // guards all of this
pid_t pid=0;                                 // 0: not running
std::string words;                           // on the cover now
int to=-1;
bool teacher=false;
std::atomic<int> shown{0};                   // pid, for lock_pid()

bool own_pipe(int p[2]) {
  if (pipe(p)!=0) return false;
  for (int i=0;i<2;i++) fcntl(p[i],F_SETFD,FD_CLOEXEC);
  return true;
}
void say(const char* s,size_t n) {
  // the agent ignores nothing about signals itself: a write to a process that is gone must not end it
#ifdef __APPLE__
  (void)!write(to,s,n);                      // F_SETNOSIGPIPE
#else
  sigset_t pipe_only,old;
  sigemptyset(&pipe_only); sigaddset(&pipe_only,SIGPIPE);
  pthread_sigmask(SIG_BLOCK,&pipe_only,&old);
  if (write(to,s,n)<0&&errno==EPIPE) {
    const timespec now{0,0};
    sigtimedwait(&pipe_only,nullptr,&now);
  }
  pthread_sigmask(SIG_SETMASK,&old,nullptr);
#endif
}
void tell() {
  if (to>=0) say(teacher?"teacher 1\n":"teacher 0\n",10);
}
bool gone() {
  int st=0;
  if (!pid||waitpid(pid,&st,WNOHANG)==0) return !pid;
  if (to>=0) close(to);
  to=-1; pid=0; shown=0;
  return true;
}
void stop() {
  if (gone()) return;
  close(to);
  to=-1;
  for (int i=0;i<250&&!gone();i++) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (!pid) return;
  kill(pid,SIGKILL);                         // it hangs
  waitpid(pid,nullptr,0);
  pid=0; shown=0;
}
}

std::string lock_on(const std::string& text) {
  std::lock_guard<std::mutex> l(mu);
  if (!gone()) {
    if (words==text) return "";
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
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa,in[0],0);
  posix_spawn_file_actions_adddup2(&fa,out[1],1);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  // ctrl+c in the agent's terminal is for the agent, which then ends this one properly
  posix_spawnattr_t at;
  posix_spawnattr_init(&at);
  posix_spawnattr_setflags(&at,POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&at,0);
  char name[]="agent",arg[]="--lock-window";
  std::string say_it=text;
  char* av[]={name,arg,say_it.data(),nullptr};
  pid_t p=0;
  const int rc=posix_spawn(&p,self.data(),&fa,&at,av,environ);
  posix_spawnattr_destroy(&at);
  posix_spawn_file_actions_destroy(&fa);
  close(in[0]); close(out[1]);
  if (rc!=0) {close(in[1]); close(out[0]); return "cannot start the lock";}
  pid=p; to=in[1]; shown=p; words=text;
  tell();
  // its answer is one line
  std::string a;
  const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(3);
  while (a.find('\n')==std::string::npos) {
    const auto left=std::chrono::duration_cast<std::chrono::milliseconds>(end-std::chrono::steady_clock::now()).count();
    pollfd f{out[0],POLLIN,0};
    const int r=left>0?poll(&f,1,(int)left):0;
    if (r<0&&errno==EINTR) continue;
    char b[256];
    const ssize_t k=r>0?read(out[0],b,sizeof b):0;
    if (k<=0) break;
    a.append(b,(size_t)k);
  }
  close(out[0]);
  if (a.rfind("ok",0)==0) return "";
  stop();
  if (a.rfind("no ",0)==0) return a.substr(3,a.find('\n')-3);
  return "the lock does not answer";
}
void lock_off() {
  std::lock_guard<std::mutex> l(mu);
  stop();
}
bool lock_is_on() {
  std::lock_guard<std::mutex> l(mu);
  return !gone();
}
void lock_teacher(bool on) {
  std::lock_guard<std::mutex> l(mu);
  if (teacher==on) return;
  teacher=on;
  tell();
}
int lock_pid() {return shown;}
