#include "updater.hpp"
#include <mbedtls/sha256.h>
#include <chrono>
#include <csignal>
#include <iostream>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
extern char**environ;
#endif
namespace fs=std::filesystem;

static fs::path with(const fs::path&p,const char*end) {fs::path q=p; q+=end; return q;}
struct Updater::sum {
  mbedtls_sha256_context c;
  sum() {mbedtls_sha256_init(&c); mbedtls_sha256_starts(&c,0);}
  ~sum() {mbedtls_sha256_free(&c);}
  void add(const char*d,size_t n) {mbedtls_sha256_update(&c,(const unsigned char*)d,n);}
  std::string end() {
    unsigned char h[32]; mbedtls_sha256_finish(&c,h);
    std::string s; for (unsigned char b:h) {s+="0123456789abcdef"[b>>4]; s+="0123456789abcdef"[b&15];}
    return s;
  }
};
// asked once, at the start: after a swap linux gives the name of the old file
fs::path Updater::self() {
  static const fs::path p=[]{
    fs::path f;
#ifdef _WIN32
    std::vector<wchar_t> b(32768);
    const DWORD n=GetModuleFileNameW(nullptr,b.data(),(DWORD)b.size());
    if (n&&n<b.size()) f=std::wstring(b.data(),n);
#elif defined(__APPLE__)
    uint32_t n=0; _NSGetExecutablePath(nullptr,&n);
    std::vector<char> b(n+1,0);
    if (_NSGetExecutablePath(b.data(),&n)==0) f=b.data();
#else
    std::error_code l; f=fs::read_symlink("/proc/self/exe",l);
#endif
    std::error_code e; const fs::path c=fs::weakly_canonical(f,e);
    return e?f:c;
  }();
  return p;
}
std::string Updater::sha_of(const fs::path&p) {
  std::ifstream f(p,std::ios::binary);
  if (!f) return "";
  sum s; std::vector<char> b(256*1024);
  while (f.read(b.data(),(std::streamsize)b.size())||f.gcount()) s.add(b.data(),(size_t)f.gcount());
  return f.bad()?"":s.end();
}
// does this program start here at all? (wrong system, missing libraries, ...)
static bool starts(const fs::path&p) {
#ifdef _WIN32
  std::wstring c=L"\""+p.wstring()+L"\" --build-info";
  STARTUPINFOW si{}; si.cb=sizeof si; PROCESS_INFORMATION pi{};
  const UINT was=SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);    // no window about a missing dll
  const BOOL ok=CreateProcessW(p.c_str(),&c[0],nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
  SetErrorMode(was);
  if (!ok) return false;
  DWORD code=1;
  if (WaitForSingleObject(pi.hProcess,20000)!=WAIT_OBJECT_0) TerminateProcess(pi.hProcess,1);
  else GetExitCodeProcess(pi.hProcess,&code);
  CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
  return code==0;
#else
  const std::string s=p.string(); std::string arg="--build-info";
  char*a[]={const_cast<char*>(s.c_str()),&arg[0],nullptr};
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  for (int i:{0,1,2}) posix_spawn_file_actions_addopen(&fa,i,"/dev/null",O_RDWR,0);
  pid_t c=0; const int e=posix_spawn(&c,s.c_str(),&fa,nullptr,a,environ);
  posix_spawn_file_actions_destroy(&fa);
  if (e) return false;
  int st=0;
  for (int i=0;i<200;i++) {
    const pid_t w=waitpid(c,&st,WNOHANG);
    if (w==c) return WIFEXITED(st)&&WEXITSTATUS(st)==0;
    if (w<0) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  kill(c,SIGKILL); waitpid(c,&st,0);
  return false;
#endif
}
// p: the running program or another. its old file stays as x.old. "" or why not
static std::string swap_in(const fs::path&p) {
  std::error_code e;
  fs::remove(with(p,".old"),e);
  fs::rename(p,with(p,".old"),e);            // works while it runs, on every system
  if (e) return "the old program cannot be moved away";
  fs::rename(with(p,".new"),p,e);
  if (!e) return "";
  std::error_code e2; fs::rename(with(p,".old"),p,e2);
  return "the new program cannot be put in place";
}
static void put(const fs::path&p,const std::string&s) {std::ofstream(p,std::ios::trunc)<<s;}
static std::string take(const fs::path&p) {std::ifstream f(p); std::string s; std::getline(f,s); return s.substr(0,200);}
// the old program again, instead of the new one
static bool revert(const fs::path&p,const std::string&why) {
  std::error_code e;
  fs::remove(with(p,".trial"),e);
  if (!fs::exists(with(p,".old"),e)) return false;
  fs::remove(with(p,".new"),e);
  fs::rename(p,with(p,".new"),e);            // deleted when the old one starts
  if (e) return false;
  fs::rename(with(p,".old"),p,e);
  if (e) {std::error_code e2; fs::rename(with(p,".new"),p,e2); return false;}
  put(with(p,".bad"),why);
  return true;
}

Updater::Updater(std::function<void(uint64_t)> get,std::function<void(const std::string&)> done):get_(std::move(get)),done_(std::move(done)) {self();}
Updater::~Updater() {
  if (th_.joinable()) th_.join();
  std::lock_guard<std::mutex> l(mu_); drop();
}
bool Updater::start() {
  const fs::path p=self();
  std::error_code e;
  sha_=sha_of(p);
  fs::remove(with(p,".new"),e);
  failed_=take(with(p,".bad"));
  updated_=fs::exists(with(p,".old"),e)||fs::exists(with(p,".trial"),e);
  if (!fs::exists(with(p,".trial"),e)) {fs::remove(with(p,".old"),e); return true;}
  const int n=std::atoi(take(with(p,".trial")).c_str());
  if (n>=3) return !back("the new program ended again and again");
  put(with(p,".trial"),std::to_string(n+1));
  trial_=true;
  return true;
}
bool Updater::back(const std::string&why) {
  trial_=false;
  if (!revert(self(),why)) return false;
  std::cerr<<"The update did not work ("<<why<<"), going back to the old program"<<std::endl;
  return true;
}
void Updater::told() {std::error_code e; failed_.clear(); fs::remove(with(self(),".bad"),e);}
std::string Updater::cannot() const {
  const fs::path p=self(),t=with(p,".try");
  if (p.empty()||sha_.empty()) return "its own program was not found";
  std::error_code e;
#ifndef _WIN32
  // a folder where everybody may delete only their own files (/tmp) lets this be written but not swapped
  if (access(p.parent_path().c_str(),W_OK)!=0) return "no right to change its program";
#endif
  bool ok; {std::ofstream o(t); ok=(bool)o;}
  fs::remove(t,e);
  return ok?"":"no right to change its program";
}
void Updater::drop() {
  if (out_.is_open()) out_.close();
  if (!to_.empty()) {std::error_code e; fs::remove(with(to_,".new"),e);}
  to_.clear(); sum_.reset(); at_=0;
}
void Updater::lost() {if (busy_) return; std::lock_guard<std::mutex> l(mu_); drop();}
void Updater::begin(const std::string&sha,uint64_t size,const fs::path&other) {
  std::string why;
  {
    if (busy_) return done_("an update is already running");
    std::lock_guard<std::mutex> l(mu_);
    drop();
    if (trial_) why="the last update is not finished";
    else if (sha.size()!=64||!size||size>MOST) why="bad update";
    else if (other.empty()) why=cannot();
    if (why.empty()) {
      to_=other.empty()?self():other; want_=sha; size_=size;
      std::error_code e;
      const auto sp=fs::space(to_.parent_path(),e);
      fs::remove(with(to_,".new"),e);
      out_.clear(); out_.open(with(to_,".new"),std::ios::binary|std::ios::trunc);
      if (sp.available<size+50ull*1024*1024) why="the disk is full";
      else if (!out_) why="no right to change its program";
      else sum_=std::make_unique<sum>();
      if (!why.empty()) drop();
    }
  }
  if (!why.empty()) return done_(why);
  std::cout<<"Update from the server ("<<size<<" bytes)"<<std::endl;
  get_(0);
}
void Updater::piece(const std::string&s) {
  if (s.size()<=HDR||s[0]!='U'||busy_) return;
  uint64_t at=0; for (size_t i=1;i<HDR;i++) at=at<<8|(unsigned char)s[i];
  const size_t n=s.size()-HDR;
  std::string why; uint64_t next=0;
  {
    std::lock_guard<std::mutex> l(mu_);
    if (to_.empty()||at!=at_||n>size_-at_) return;
    if (!out_.write(s.data()+HDR,(std::streamsize)n)) {why="the disk is full"; drop();}
    else {
      sum_->add(s.data()+HDR,n); next=at_+=n;
      if (at_==size_) {
        out_.close();
        if (!out_||sum_->end()!=want_) {why="it arrived damaged"; drop();}
        else busy_=true;
      }
    }
  }
  if (!why.empty()) return done_(why);
  if (!busy_) return get_(next);
  if (th_.joinable()) th_.join();
  th_=std::thread([this]{finish();});        // trying it out takes a moment
}
void Updater::finish() {
  std::string why;
  {
    std::lock_guard<std::mutex> l(mu_);
    const fs::path n=with(to_,".new");
    std::error_code e;
    const auto was=fs::status(to_,e).permissions();
    fs::permissions(n,e||was==fs::perms::unknown?fs::perms::owner_all:was|fs::perms::owner_exec,e);
    if (!starts(n)) why="the new program does not start on this computer";
    else {
      const bool me=to_==self();
      if (me) put(with(to_,".trial"),"0");
      why=swap_in(to_);
      if (me&&!why.empty()) fs::remove(with(to_,".trial"),e);
    }
    if (why.empty()) to_.clear();
    drop();
  }
  busy_=false;
  std::cout<<(why.empty()?"Updated":"Not updated: "+why)<<std::endl;
  done_(why);
}
bool Updater::tick(bool in) {
  std::error_code e;
  if (trial_) {
    if (in) {fs::remove(with(self(),".trial"),e); trial_=false; tidy_=30; std::cout<<"The update works"<<std::endl;}
    else if (++age_>120) return back("the new program could not sign in to the server");
  }
  if (tidy_>0&&--tidy_>=0&&fs::remove(with(self(),".old"),e)) tidy_=0;     // windows: not while the old one still ends
  return false;
}
void Updater::again(char**argv) {
  const fs::path p=self(),trial=with(p,".trial");
  std::error_code e;
#ifdef _WIN32
  (void)argv;
  auto go=[&](HANDLE&h) {
    std::wstring c=GetCommandLineW();
    STARTUPINFOW si{}; si.cb=sizeof si; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(p.c_str(),&c[0],nullptr,nullptr,TRUE,0,nullptr,nullptr,&si,&pi)) return false;
    CloseHandle(pi.hThread); h=pi.hProcess;
    return true;
  };
  std::signal(SIGINT,SIG_DFL);
  HANDLE h=nullptr;
  const bool ok=go(h);
  // stays until the new one has signed in: should it end before that, the old one comes back
  for (int i=0;ok&&i<300&&fs::exists(trial,e);i++) if (WaitForSingleObject(h,1000)==WAIT_OBJECT_0) break;
  if (fs::exists(trial,e)&&(!ok||WaitForSingleObject(h,0)==WAIT_OBJECT_0)&&revert(p,"the new program ended by itself")) go(h);
#else
  // the new one takes over this process. a second one watches: should it end before it has
  // signed in, the old one comes back
  const pid_t me=getpid();
  if (fs::exists(trial,e)&&fork()==0) {
    for (int s:{SIGINT,SIGTERM,SIGHUP}) std::signal(s,SIG_DFL);
    while (getppid()==me&&fs::exists(trial,e)) usleep(500*1000);
    if (!fs::exists(trial,e)||!revert(p,"the new program ended by itself")) _exit(0);
  }
  for (int f=3;f<1024;f++) fcntl(f,F_SETFD,FD_CLOEXEC);
  execv(p.c_str(),argv);
  std::cerr<<"The program could not be started again"<<std::endl;
#endif
}
