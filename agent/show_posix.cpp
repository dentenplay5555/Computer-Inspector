// the window with the teacher's screen is a process of its own on macos and linux: this same
// program, started with --show-window. it goes away when its input is closed, so also when the
// agent crashed
#include "show.hpp"
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0                       // SO_NOSIGPIPE below
#endif
extern char** environ;

namespace {
// only the thread of Show uses these
pid_t pid=0;
int fd=-1;
bool closed=true;

using clk=std::chrono::steady_clock;
int left(clk::time_point end) {
  const auto n=std::chrono::duration_cast<std::chrono::milliseconds>(end-clk::now()).count();
  return n>0?(int)n:0;
}
// the next letter; 0: none within ms, or it is gone (then closed is true)
char hear(int ms) {
  const auto end=clk::now()+std::chrono::milliseconds(ms);
  while (!closed) {
    pollfd p{fd,POLLIN,0};
    const int r=poll(&p,1,left(end));
    if (r<0&&errno==EINTR) continue;
    if (r<=0) return 0;
    char c=0;
    const ssize_t n=recv(fd,&c,1,0);
    if (n<0&&(errno==EINTR||errno==EAGAIN)) continue;
    if (n<=0||c==SHOW_CLOSED) {closed=true; return 0;}
    return c;
  }
  return 0;
}
bool give(const char*p,size_t n,clk::time_point end) {
  while (n&&!closed) {
    const ssize_t k=send(fd,p,n,MSG_NOSIGNAL);
    if (k>0) {p+=k; n-=(size_t)k; continue;}
    if (k<0&&errno==EINTR) continue;
    if (k<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK) {closed=true; break;}
    pollfd f{fd,POLLOUT,0};
    if (poll(&f,1,left(end))==0) {closed=true; break;}   // it hangs
  }
  return !n;
}
}

std::string show_open() {
  show_close();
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
  int s[2];
  if (socketpair(AF_UNIX,SOCK_STREAM,0,s)!=0) return "error";
  for (int x:s) fcntl(x,F_SETFD,FD_CLOEXEC);
  fcntl(s[0],F_SETFL,O_NONBLOCK);
#ifdef __APPLE__
  const int yes=1;
  for (int x:s) setsockopt(x,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof yes);
#endif
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa,s[1],0);
  posix_spawn_file_actions_addopen(&fa,1,"/dev/null",O_WRONLY,0);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  posix_spawnattr_t at;                      // ctrl+c in the agent's terminal is for the agent
  posix_spawnattr_init(&at);
  posix_spawnattr_setflags(&at,POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&at,0);
  char name[]="agent",arg[]="--show-window";
  char* av[]={name,arg,nullptr};
  const int rc=posix_spawn(&pid,self.data(),&fa,&at,av,environ);
  posix_spawnattr_destroy(&at);
  posix_spawn_file_actions_destroy(&fa);
  close(s[1]);
  if (rc!=0) {close(s[0]); pid=0; return "cannot start the window";}
  fd=s[0]; closed=false;
  const char c=hear(5000);
  if (c==SHOW_READY) return "";
  std::string why;
  if (c==SHOW_NO) for (char x;why.size()<200&&(x=hear(500))!=0;) why+=x;
  show_close();
  return why.empty()?"the window does not answer":why;
}
bool show_picture(const char*jpg,size_t n) {
  const uint32_t len=(uint32_t)n;
  const auto end=clk::now()+std::chrono::seconds(5);
  if (!give((const char*)&len,sizeof len,end)||!give(jpg,n,end)) return false;
  return hear(5000)==SHOW_TAKEN;
}
bool show_closed() {
  while (hear(0)) {}
  return closed;
}
void show_close() {
  if (fd>=0) close(fd);
  fd=-1; closed=true;
  if (!pid) return;
  for (int i=0;i<100;i++) {
    const pid_t r=waitpid(pid,nullptr,WNOHANG);
    if (r==pid||(r<0&&errno!=EINTR)) {pid=0; return;}
    usleep(20000);
  }
  kill(pid,SIGKILL);                         // it hangs
  waitpid(pid,nullptr,0);
  pid=0;
}
