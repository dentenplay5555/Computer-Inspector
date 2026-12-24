#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <wtsapi32.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif
#include "autostart.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
using json=nlohmann::json;
namespace fs=std::filesystem;

static uint64_t hash_of(const std::string&s) {
  uint64_t h=1469598103934665603ULL;
  for (unsigned char c:s) {h^=c; h*=1099511628211ULL;}
  return h;
}
Single::Single(const std::string&keyfile) {
  std::error_code e;
  const fs::path p=fs::weakly_canonical(fs::path(keyfile),e);
  name_="computer-inspector-agent-"+std::to_string(hash_of((e?fs::path(keyfile):p).u8string()));
}
bool Single::wait(int ms) {
  // an agent that updated itself or was just ended may need a moment
  for (;;ms-=100) {
#ifdef _WIN32
    h_=CreateMutexA(nullptr,FALSE,("Local\\"+name_).c_str());
    if (h_&&GetLastError()!=ERROR_ALREADY_EXISTS) return true;
    if (h_) CloseHandle((HANDLE)h_);         // without it: another account has it
    h_=nullptr;
#else
    const char*d=std::getenv("XDG_RUNTIME_DIR");
    if (!d||!*d) d=std::getenv("TMPDIR");
    const std::string p=std::string(d&&*d?d:"/tmp")+"/"+name_+"-"+std::to_string(getuid())+".lock";
    if (fd_<0) fd_=open(p.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (fd_<0||flock(fd_,LOCK_EX|LOCK_NB)==0) return true;   // no place for a lock: go on without
#endif
    if (ms<=0) {release(); return false;}
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}
void Single::release() {
#ifdef _WIN32
  if (h_) CloseHandle((HANDLE)h_);
  h_=nullptr;
#else
  if (fd_>=0) {flock(fd_,LOCK_UN); close(fd_);}
  fd_=-1;
#endif
}

#ifdef _WIN32
namespace {
const wchar_t RUN[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t OFF[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
const wchar_t NAME[]=L"ComputerInspectorAgent";
std::wstring wide(const std::string&s) {     // from argv
  const int n=MultiByteToWideChar(CP_ACP,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w((size_t)n,L'\0');
  MultiByteToWideChar(CP_ACP,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
std::wstring quoted(const std::wstring&s) {  // as CommandLineToArgvW reads it
  std::wstring o=L"\""; size_t b=0;
  for (wchar_t c:s) {
    if (c==L'\\') {b++; continue;}
    o.append(c==L'"'?b*2+1:b,L'\\'); b=0; o+=c;
  }
  o.append(b*2,L'\\');
  return o+L"\"";
}
std::wstring sid_text(PSID s) {
  LPWSTR t=nullptr; std::wstring w;
  if (ConvertSidToStringSidW(s,&t)) {w=t; LocalFree(t);}
  return w;
}
std::wstring my_sid() {
  HANDLE t=nullptr; std::wstring w;
  if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&t)) return w;
  DWORD n=0; GetTokenInformation(t,TokenUser,nullptr,0,&n);
  std::vector<unsigned char> b(n);
  if (n&&GetTokenInformation(t,TokenUser,b.data(),n,&n)) w=sid_text(reinterpret_cast<TOKEN_USER*>(b.data())->User.Sid);
  CloseHandle(t);
  return w;
}
// the account that sits here. the agent can run as another one: started with an administrator's password
std::wstring student_sid() {
  auto ask=[](WTS_INFO_CLASS c) {
    LPWSTR p=nullptr; DWORD n=0; std::wstring w;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,c,&p,&n)&&p) {w=p; WTSFreeMemory(p);}
    return w;
  };
  const std::wstring user=ask(WTSUserName),dom=ask(WTSDomainName);
  if (user.empty()) return L"";
  unsigned char sid[SECURITY_MAX_SID_SIZE]; wchar_t d[300]; DWORD n=sizeof sid,m=300; SID_NAME_USE k;
  if (!LookupAccountNameW(nullptr,(dom.empty()?user:dom+L"\\"+user).c_str(),sid,&n,d,&m,&k)) return L"";
  return sid_text(sid);
}
std::string say(LSTATUS s) {return s==ERROR_ACCESS_DENIED?"not admin":"windows error "+std::to_string(s);}
}
json Autostart::set(bool on) {
  on_=false;
  if (!cannot_.empty()) return {{"on",false},{"why",cannot_}};
  const std::wstring who=student_sid();
  if (who.empty()) return {{"on",false},{"why","nobody"}};
  HKEY k=nullptr;
  // its own key, also when the agent runs as somebody else
  LSTATUS s=RegCreateKeyExW(HKEY_USERS,(who+L"\\"+RUN).c_str(),0,nullptr,0,KEY_READ|KEY_WRITE,nullptr,&k,nullptr);
  if (s!=ERROR_SUCCESS) return {{"on",false},{"why",say(s)}};
  std::string why;
  if (!on) {
    s=RegDeleteValueW(k,NAME);
    if (s!=ERROR_SUCCESS&&s!=ERROR_FILE_NOT_FOUND) why=say(s);
  } else {
    wchar_t exe[2000]; const DWORD n=GetModuleFileNameW(nullptr,exe,2000);
    // conhost: the plain console window, which can be hidden. the terminal of windows 11 cannot
    std::wstring c=L"conhost.exe "+quoted(std::wstring(exe,n));
    for (auto&a:args_) c+=L" "+quoted(wide(a));
    s=n&&n<2000?RegSetValueExW(k,NAME,0,REG_SZ,(const BYTE*)c.c_str(),(DWORD)((c.size()+1)*sizeof(wchar_t))):ERROR_BAD_PATHNAME;
    if (s!=ERROR_SUCCESS) why=say(s);
    else {
      on_=true; keep_key();
      // switched off in the task manager: windows leaves it out. that is said, not changed
      BYTE b[64]; DWORD z=sizeof b;
      if (RegGetValueW(HKEY_USERS,(who+L"\\"+OFF).c_str(),NAME,RRF_RT_REG_BINARY,nullptr,b,&z)==ERROR_SUCCESS&&z&&(b[0]&1)) why="switched off";
    }
  }
  RegCloseKey(k);
  return {{"on",on?on_&&why.empty():!why.empty()},{"why",why}};
}
// only the account that joined may read the key. the student's agent needs it too, when that was another one
void Autostart::keep_key() {
  if (!on_) return;
  const std::wstring who=student_sid(),file=fs::path(wide(key_)).wstring();
  if (who.empty()||who==my_sid()) return;
  PSID sid=nullptr; PACL old=nullptr,now=nullptr; PSECURITY_DESCRIPTOR d=nullptr;
  if (ConvertStringSidToSidW(who.c_str(),&sid)&&GetNamedSecurityInfoW(file.c_str(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&old,nullptr,&d)==ERROR_SUCCESS) {
    EXPLICIT_ACCESS_W a{};
    a.grfAccessPermissions=FILE_GENERIC_READ|FILE_GENERIC_WRITE|DELETE; a.grfAccessMode=GRANT_ACCESS; a.grfInheritance=NO_INHERITANCE;
    a.Trustee.TrusteeForm=TRUSTEE_IS_SID; a.Trustee.TrusteeType=TRUSTEE_IS_USER; a.Trustee.ptstrName=(LPWSTR)sid;
    if (SetEntriesInAclW(1,&a,old,&now)==ERROR_SUCCESS)
      SetNamedSecurityInfoW(const_cast<LPWSTR>(file.c_str()),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,now,nullptr);
  }
  if (now) LocalFree(now);
  if (d) LocalFree(d);
  if (sid) LocalFree(sid);
}
void hide_console() {if (const HWND w=GetConsoleWindow()) ShowWindow(w,SW_HIDE);}
#else
namespace {
std::string program() {
#ifdef __APPLE__
  char b[4096]; uint32_t n=sizeof b;
  std::error_code e;
  return _NSGetExecutablePath(b,&n)==0?fs::weakly_canonical(b,e).string():"";
#else
  std::error_code e;
  std::string s=fs::read_symlink("/proc/self/exe",e).string();
  const std::string gone=" (deleted)";       // replaced by an update meanwhile
  if (s.size()>gone.size()&&s.compare(s.size()-gone.size(),gone.size(),gone)==0) s.resize(s.size()-gone.size());
  return s;
#endif
}
std::string read_f(const fs::path&p) {std::ifstream f(p,std::ios::binary); return {std::istreambuf_iterator<char>(f),{}};}
#ifdef __APPLE__
std::string item(const std::string&s) {
  std::string o;
  for (char c:s) o+=c=='&'?"&amp;":c=='<'?"&lt;":c=='>'?"&gt;":std::string(1,c);
  return "    <string>"+o+"</string>\n";
}
fs::path place(const char*home) {return fs::path(home)/"Library/LaunchAgents/com.computer-inspector.agent.plist";}
std::string entry(const std::string&exe,const std::vector<std::string>&args) {
  std::string s="<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\">\n<dict>\n  <key>Label</key><string>com.computer-inspector.agent</string>\n  <key>ProgramArguments</key>\n  <array>\n"+item(exe);
  for (auto&a:args) s+=item(a);
  return s+"  </array>\n  <key>RunAtLoad</key><true/>\n  <key>ProcessType</key><string>Interactive</string>\n</dict>\n</plist>\n";
}
std::string no_starter() {return "";}
#else
std::string item(const std::string&s) {      // quoted for Exec=, where a desktop file escapes the backslash once more
  std::string o="\"";
  for (char c:s) {
    if (c=='"'||c=='`'||c=='$') o+="\\\\";
    if (c=='\\') o+="\\\\\\";
    if (c=='%') o+="%";
    o+=c;
  }
  return o+"\"";
}
fs::path place(const char*home) {
  const char*x=std::getenv("XDG_CONFIG_HOME");
  return (x&&*x?fs::path(x):fs::path(home)/".config")/"autostart/computer-inspector-agent.desktop";
}
std::string entry(const std::string&exe,const std::vector<std::string>&args) {
  std::string s="[Desktop Entry]\nType=Application\nName=Computer Inspector\nComment=Classroom computer agent\nTerminal=false\nExec="+item(exe);
  for (auto&a:args) s+=" "+item(a);
  return s+"\n";
}
// plain window managers do not start what is in that folder, unless systemd does it for them
std::string no_starter() {
  const char*d=std::getenv("XDG_CURRENT_DESKTOP");
  std::string s=d?d:"";
  for (char&c:s) if (c>='A'&&c<='Z') c+=32;
  for (const char*w:{"hyprland","sway","river","niri","wayfire","i3","bspwm","dwm"})
    if (s.find(w)!=std::string::npos) return std::system("systemctl --user -q is-active xdg-desktop-autostart.target >/dev/null 2>&1")==0?"":"no autostart";
  return "";
}
#endif
}
json Autostart::set(bool on) {
  on_=false;
  if (!cannot_.empty()) return {{"on",false},{"why",cannot_}};
  if (geteuid()==0) return {{"on",false},{"why","root"}};
  const char*home=std::getenv("HOME");
  const std::string exe=program();
  if (!home||!*home||exe.empty()) return {{"on",false},{"why","no home folder"}};
  const fs::path p=place(home);
  std::error_code e;
  if (!on) {
    if (!fs::exists(p,e)) return {{"on",false},{"why",""}};
    fs::remove(p,e);
    return {{"on",(bool)e},{"why",e?e.message():""}};
  }
  const std::string s=entry(exe,args_);
  if (read_f(p)!=s) {
    fs::create_directories(p.parent_path(),e);
    std::ofstream f(p,std::ios::binary|std::ios::trunc); f<<s; f.close();
    if (!f) return {{"on",false},{"why","cannot write "+p.string()}};
  }
  const std::string why=no_starter();
  on_=why.empty();
  return {{"on",on_},{"why",why}};
}
void Autostart::keep_key() {}
void hide_console() {}
#endif
