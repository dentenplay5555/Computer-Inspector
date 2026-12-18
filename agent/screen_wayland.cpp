// screen capture on wayland: "grim -t ppm -" writes one raw picture to a pipe. started
// directly (no shell) and nothing touches the disk
#include "screen_wayland.hpp"
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace {
int64_t now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
constexpr size_t MAX_PPM=512u*1024*1024;

// the whole output of grim; false if it is missing, fails or takes over 3 s
bool run_grim(std::string& out) {
  int p[2];
  if (pipe2(p,O_CLOEXEC)!=0) return false;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  posix_spawn_file_actions_adddup2(&fa,p[1],1);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  const char* av[]={"grim","-t","ppm","-",nullptr};
  pid_t pid=0;
  int rc=posix_spawnp(&pid,av[0],&fa,nullptr,const_cast<char**>(av),environ);
  posix_spawn_file_actions_destroy(&fa);
  close(p[1]);
  if (rc!=0) {close(p[0]); return false;}
  out.clear();
  bool ended=false;
  const int64_t end=now_ms()+3000;
  static char buf[1<<16];                    // the stream thread is the only caller
  while (out.size()<MAX_PPM) {
    int64_t left=end-now_ms();
    if (left<=0) break;
    pollfd f{p[0],POLLIN,0};
    int r=poll(&f,1,(int)left);
    if (r<0&&errno==EINTR) continue;
    if (r<=0) break;
    ssize_t n=read(p[0],buf,sizeof buf);
    if (n<0&&errno==EINTR) continue;
    if (n<=0) {ended=n==0; break;}
    out.append(buf,(size_t)n);
  }
  close(p[0]);
  if (!ended) kill(pid,SIGKILL);
  int st=0;
  while (waitpid(pid,&st,0)<0&&errno==EINTR) {}
  return ended&&WIFEXITED(st)&&WEXITSTATUS(st)==0;
}
}

bool on_wayland() {
  const char* d=std::getenv("WAYLAND_DISPLAY");
  return d&&*d;
}

bool grab_wayland(std::vector<uint8_t>& rgb,int& w,int& h) {
  static std::string ppm;
  static int64_t next_try=0;
  static bool told=false;
  if (now_ms()<next_try) return false;
  int max=0,skip=0;
  // header: "P6 <width> <height> 255" and one white space, then rgb rows from the top
  bool ok=run_grim(ppm)&&std::sscanf(ppm.c_str(),"P6 %d %d %d%n",&w,&h,&max,&skip)==3
    &&w>0&&h>0&&w<=32768&&h<=32768&&max==255&&ppm.size()>=(size_t)skip+1+(size_t)w*h*3;
  if (!ok) {
    next_try=now_ms()+5000;
    if (!told) {
      told=true;
      std::fprintf(stderr,"[stream] cannot capture this wayland session: it needs the grim program and a "
        "compositor that supports it (hyprland, sway, ...). on gnome or kde, log in to an x11 session\n");
    }
    return false;
  }
  auto first=ppm.begin()+skip+1;
  rgb.assign(first,first+(std::ptrdiff_t)((size_t)w*h*3));
  return true;
}
