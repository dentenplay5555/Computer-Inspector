// macos and linux: only what any user can read. there is no permission prompt to watch for, and
// programs that crash are not reported
#include "events.hpp"
#include <cstdio>
#include <cstring>
#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/time.h>
#else
#include <fstream>
#include <utmp.h>
#include <vector>
#endif

static std::string out_of(const char*cmd) {
  std::string s; char b[512];
  FILE*f=popen(cmd,"r");
  if (!f) return s;
  while (s.size()<65536&&std::fgets(b,sizeof b,f)) s+=b;
  pclose(f);
  return s;
}

bad_end last_bad_end() {
#ifdef __APPLE__
  // newest first. two starts without a shutdown between them
  const std::string s=out_of("/usr/bin/last reboot shutdown 2>/dev/null");
  const size_t e=s.find('\n');
  if (s.rfind("reboot",0)!=0||e==std::string::npos||s.compare(e+1,6,"reboot")!=0) return {};
  timeval t{}; size_t n=sizeof t;
  if (sysctlbyname("kern.boottime",&t,&n,nullptr,0)!=0) return {};
  return {(int64_t)t.tv_sec*1000,""};
#else
  std::ifstream f("/var/log/wtmp",std::ios::binary);
  struct utmp u{};
  int64_t boot=0; bool first=true,down=false,bad=false;
  while (f.read((char*)&u,sizeof u)) {
    if (u.ut_type==RUN_LVL&&std::strncmp(u.ut_user,"shutdown",8)==0) down=true;
    else if (u.ut_type==BOOT_TIME) {bad=!first&&!down; first=false; down=false; boot=(int64_t)u.ut_tv.tv_sec*1000;}
  }
  return bad?bad_end{boot,""}:bad_end{};
#endif
}

std::string pc_ending() {
#ifdef __APPLE__
  return "";                                 // a logout looks the same from here
#else
  if (out_of("systemctl is-system-running 2>/dev/null").rfind("stopping",0)!=0) return "";
  return out_of("systemctl list-jobs --no-legend --plain 2>/dev/null").find("reboot.target")!=std::string::npos?"restart":"off";
#endif
}

void Events::start() {}
void Events::stop() {}
