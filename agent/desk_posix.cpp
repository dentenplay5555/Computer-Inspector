// desktop notices, messages and locking on linux and macos. programs are started directly
// (posix_spawn, no shell), and text only ever travels as an argument, so nothing in it is
// run or interpreted
#include "desk.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fcntl.h>
#include <functional>
#include <mutex>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <dlfcn.h>
#endif

extern char** environ;

namespace {
// starts args[0] (looked up in PATH), its output to out; -1 if it could not be started, else its pid
pid_t spawn(const std::vector<std::string>& args,int out=-1) {
  std::vector<char*> av;
  for (const auto& a:args) av.push_back(const_cast<char*>(a.c_str()));
  av.push_back(nullptr);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  if (out>=0) posix_spawn_file_actions_adddup2(&fa,out,1);
  else posix_spawn_file_actions_addopen(&fa,1,"/dev/null",O_WRONLY,0);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  pid_t pid=0;
  int rc=posix_spawnp(&pid,av[0],&fa,nullptr,av.data(),environ);
  posix_spawn_file_actions_destroy(&fa);
  return rc==0?pid:-1;
}
// without waiting; done() runs when it ends. false if it could not be started
bool spawn_bg(const std::vector<std::string>& args,std::function<void()> done=nullptr) {
  pid_t pid=spawn(args);
  if (pid<0) return false;
  std::thread([pid,done]{int st=0; waitpid(pid,&st,0); if (done) done();}).detach();   // no zombie
  return true;
}
// waits up to ms for it to end: its exit code, -1 if it could not be started, -2 if still running
int spawn_wait(const std::vector<std::string>& args,int ms) {
  pid_t pid=spawn(args);
  if (pid<0) return -1;
  for (int t=0;t<ms;t+=50) {
    int st=0;
    if (waitpid(pid,&st,WNOHANG)==pid) return WIFEXITED(st)?WEXITSTATUS(st):-3;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  std::thread([pid]{int st=0; waitpid(pid,&st,0);}).detach();
  return -2;
}
std::atomic<int> open_msgs{0};
}

void desk_notify(const std::string& title,const std::string& text) {
  try {
#ifdef __APPLE__
    // "on run argv" takes the text as data, it is never part of the script itself
    spawn_bg({"osascript","-e","on run argv","-e",
      "display notification (item 2 of argv) with title (item 1 of argv)","-e","end run",title,text});
#else
    spawn_bg({"notify-send","--app-name=Computer Inspector",title,text});
#endif
  } catch (...) {}
}

#ifdef __APPLE__
void desk_banner(const std::string&) {}      // no full-resolution view yet
#else
namespace {
// a notification that stays until it is taken away again. gdbus comes with every desktop that
// has notifications. its own thread, as a desktop without them answers late or never
class banner {
public:
  ~banner() {
    {std::lock_guard<std::mutex> l(mu_); end_=true; want_.clear();}
    cv_.notify_all();
    if (th_.joinable()) th_.join();
  }
  void set(const std::string& text) {
    std::lock_guard<std::mutex> l(mu_);
    if (text==want_) return;
    want_=text;
    if (!th_.joinable()) th_=std::thread([this]{run();});
    cv_.notify_all();
  }
private:
  void run() {
    std::unique_lock<std::mutex> l(mu_);
    for (;;) {
      cv_.wait(l,[&]{return end_||want_!=shown_;});
      if (want_==shown_) return;             // end_, and nothing left to take away
      shown_=want_;
      const std::string t=shown_;
      l.unlock();
      if (t.empty()) {if (id_) call("CloseNotification",{std::to_string(id_)}); id_=0;}
      else {
        // the id in the answer "(uint32 7,)" lets the next call replace this one
        std::string a=call("Notify",{"'Computer Inspector'",std::to_string(id_),"''","'Computer Inspector'","'"+t+"'",
          "@as []","{'urgency': <byte 2>, 'resident': <true>}","0"});
        unsigned n=0;
        if (std::sscanf(a.c_str(),"(uint32 %u",&n)==1) id_=n;
        else desk_notify("Computer Inspector",t);
      }
      l.lock();
    }
  }
  static std::string call(const char* method,const std::vector<std::string>& args) {
    std::vector<std::string> v={"gdbus","call","--session","--timeout","3","--dest","org.freedesktop.Notifications",
      "--object-path","/org/freedesktop/Notifications","--method",std::string("org.freedesktop.Notifications.")+method,"--"};
    v.insert(v.end(),args.begin(),args.end());
    int p[2];
    if (pipe2(p,O_CLOEXEC)!=0) return "";
    pid_t pid=spawn(v,p[1]);
    close(p[1]);
    std::string out;
    char b[256];
    for (ssize_t n;pid>0&&(n=read(p[0],b,sizeof b))>0;) out.append(b,(size_t)n);
    close(p[0]);
    if (pid>0) {int st=0; waitpid(pid,&st,0);}
    return out;
  }
  std::mutex mu_;
  std::condition_variable cv_;
  std::thread th_;
  std::string want_,shown_;                  // "": nothing
  unsigned id_=0;                            // the notification on the screen
  bool end_=false;
};
}
void desk_banner(const std::string& text) {
  try {static banner b; b.set(text);} catch (...) {}
}
#endif

std::string desk_message(const std::string& title,const std::string& text) {
  try {
    if (open_msgs>=3) return "busy";
    auto done=[]{open_msgs--;};
    open_msgs++;
#ifdef __APPLE__
    // a dialog with one button, in front of other windows; it closes itself after an hour
    if (spawn_bg({"osascript","-e","on run argv","-e","activate","-e",
        "display dialog (item 2 of argv) with title (item 1 of argv) buttons {\"OK\"} default button 1 "
        "with icon note giving up after 3600","-e","end run",title,text},done)) return "";
#else
    if (spawn_bg({"zenity","--info","--no-markup","--title="+title,"--text="+text},done)) return "";
    if (spawn_bg({"kdialog","--title",title,"--msgbox",text},done)) return "";
    open_msgs--;
    // no dialog program: a notice that stays until clicked is the next best thing
    if (spawn_bg({"notify-send","--urgency=critical","--app-name=Computer Inspector",title,text})) return "";
    return "no dialog program (install zenity or kdialog)";
#endif
    open_msgs--;
    return "cannot start osascript";
  } catch (...) {
    return "error";
  }
}

std::string desk_lock() {
  try {
#ifdef __APPLE__
    // the same call as the lock screen item in the apple menu (login.framework)
    if (void* h=dlopen("/System/Library/PrivateFrameworks/login.framework/Versions/Current/login",RTLD_LAZY)) {
      using lock_fn=int(*)();
      if (auto f=(lock_fn)dlsym(h,"SACLockScreenImmediate")) {f(); return "";}
    }
    // display sleep locks the screen when a password is required right after sleep
    int rc=spawn_wait({"pmset","displaysleepnow"},3000);
    return rc==0||rc==-2?std::string():"pmset failed";
#else
    // the first one that works: logind (most desktops), then the desktop's own lockers
    const std::vector<std::vector<std::string>> ways={
      {"loginctl","lock-session"},
      {"xdg-screensaver","lock"},
      {"gnome-screensaver-command","--lock"},
      {"xscreensaver-command","-lock"},
      {"dm-tool","lock"}};
    for (const auto& w:ways) {
      int rc=spawn_wait(w,3000);
      if (rc==0||rc==-2) return "";
    }
    return "no screen locker answered (loginctl, xdg-screensaver, ...)";
#endif
  } catch (...) {
    return "error";
  }
}
