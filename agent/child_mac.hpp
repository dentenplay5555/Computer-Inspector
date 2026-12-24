#pragma once
#include <cerrno>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
extern char** environ;
// this program started a second time for a window: that needs the program's main thread, which the
// agent uses for its own work. it is sent lines and ends when the agent does
class child_window {
public:
  explicit child_window(const char* arg):arg_(arg) {}
  bool say(const std::string& line) {
    for (int i=0;i<2;i++) {
      if (to_<0&&!start()) return false;
      if (write_all(line+"\n")) return true;
      stop();                                // it was ended by somebody: once more
    }
    return false;
  }
  void stop() {
    if (to_<0) return;
    close(to_);
    to_=-1;
    int st=0;
    waitpid(pid_,&st,0);
  }
private:
  bool start() {
    uint32_t n=0;
    _NSGetExecutablePath(nullptr,&n);
    std::vector<char> self(n+1,'\0');
    int p[2];
    if (_NSGetExecutablePath(self.data(),&n)!=0||pipe(p)!=0) return false;
    // other programs the agent starts must not keep this end open
    fcntl(p[0],F_SETFD,FD_CLOEXEC); fcntl(p[1],F_SETFD,FD_CLOEXEC);
    fcntl(p[1],F_SETNOSIGPIPE,1);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa,p[0],0);
    posix_spawn_file_actions_addopen(&fa,1,"/dev/null",O_WRONLY,0);
    posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
    char* av[]={self.data(),const_cast<char*>(arg_),nullptr};
    const int rc=posix_spawn(&pid_,self.data(),&fa,nullptr,av,environ);
    posix_spawn_file_actions_destroy(&fa);
    close(p[0]);
    if (rc!=0) {close(p[1]); return false;}
    to_=p[1];
    return true;
  }
  bool write_all(const std::string& s) {
    for (size_t i=0;i<s.size();) {
      const ssize_t n=write(to_,s.data()+i,s.size()-i);
      if (n<0&&errno==EINTR) continue;
      if (n<=0) return false;
      i+=(size_t)n;
    }
    return true;
  }
  const char* arg_;
  int to_=-1;                                // its input, -1: not running
  pid_t pid_=0;
};
#ifdef __OBJC__
// the other side: got() on the main thread for every line
inline void child_lines(void(^got)(NSString*)) {
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^{
    std::string line;
    char b[512];
    for (ssize_t n;(n=read(0,b,sizeof b))>0;)
      for (ssize_t i=0;i<n;i++) {
        if (b[i]!='\n') {line+=b[i]; continue;}
        NSString* t=[NSString stringWithUTF8String:line.c_str()];
        line.clear();
        if (t) dispatch_async(dispatch_get_main_queue(),^{got(t);});
      }
    _exit(0);                                // the agent closed it, or is gone
  });
}
#endif
