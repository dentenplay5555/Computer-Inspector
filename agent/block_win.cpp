// running programs on windows. only those in this desktop session; one that windows does not
// let this user close (another user's, some that run as administrator) says so
#include "block.hpp"
#include "common/apps.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <wtsapi32.h>
#include <algorithm>

namespace {
std::string utf8(const std::wstring&w) {
  if (w.empty()) return "";
  int n=WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);
  std::string s(n>0?n:0,'\0');
  if (n>0) WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),&s[0],n,nullptr,nullptr);
  return s;
}
std::wstring path_of(HANDLE h) {
  std::wstring p(32768,L'\0');
  DWORD n=(DWORD)p.size();
  if (!QueryFullProcessImageNameW(h,0,&p[0],&n)) return L"";
  p.resize(n);
  return p;
}
std::wstring path_of(DWORD pid) {
  HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
  if (!h) return L"";
  std::wstring p=path_of(h);
  CloseHandle(h);
  return p;
}
bool in_windows(const std::wstring&p) {
  wchar_t w[MAX_PATH]; UINT n=GetSystemWindowsDirectoryW(w,MAX_PATH);
  return p.empty()||(n&&p.size()>n&&p[n]==L'\\'&&_wcsnicmp(p.c_str(),w,n)==0);
}
// the names written inside the file; they stay when the file is renamed
std::string inside(const std::wstring&path,const wchar_t*what) {
  DWORD z=0,n=GetFileVersionInfoSizeW(path.c_str(),&z);
  if (!n||n>4*1024*1024) return "";
  std::vector<char> b(n);
  if (!GetFileVersionInfoW(path.c_str(),0,n,b.data())) return "";
  struct lang {WORD l,c;}*t=nullptr; UINT tn=0;
  if (!VerQueryValueW(b.data(),L"\\VarFileInfo\\Translation",(void**)&t,&tn)||tn<sizeof(lang)) return "";
  wchar_t q[80]; swprintf(q,80,L"\\StringFileInfo\\%04x%04x\\%ls",t->l,t->c,what);
  wchar_t*v=nullptr; UINT vn=0;
  if (!VerQueryValueW(b.data(),q,(void**)&v,&vn)||!vn) return "";
  return utf8(std::wstring(v,wcsnlen(v,vn)));
}
template<class F> void each(F f) {
  DWORD mine=0; ProcessIdToSessionId(GetCurrentProcessId(),&mine);
  // ProcessIdToSessionId says nothing about a process that gives us no access; this does
  std::map<DWORD,DWORD> ses;
  WTS_PROCESS_INFOW*w=nullptr; DWORD n=0;
  if (WTSEnumerateProcessesW(WTS_CURRENT_SERVER_HANDLE,0,1,&w,&n)) {
    for (DWORD i=0;i<n;i++) ses[w[i].ProcessId]=w[i].SessionId;
    WTSFreeMemory(w);
  }
  HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
  if (s==INVALID_HANDLE_VALUE) return;
  PROCESSENTRY32W e{}; e.dwSize=sizeof e;
  for (BOOL ok=Process32FirstW(s,&e);ok;ok=Process32NextW(s,&e)) {
    auto i=ses.find(e.th32ProcessID);
    if (e.th32ProcessID>4&&i!=ses.end()&&i->second==mine) f(e);
  }
  CloseHandle(s);
}
BOOL CALLBACK win_pid(HWND w,LPARAM a) {
  if (IsWindowVisible(w)&&GetWindowTextLengthW(w)>0) {DWORD p=0; GetWindowThreadProcessId(w,&p); reinterpret_cast<std::set<DWORD>*>(a)->insert(p);}
  return TRUE;
}
}

int own_pid() {return (int)GetCurrentProcessId();}

std::vector<proc> proc_list(const std::set<std::string>&known) {
  std::vector<proc> v;
  each([&](const PROCESSENTRY32W&e){
    proc p;
    p.pid=(int)e.th32ProcessID; p.ppid=(int)e.th32ParentProcessID; p.name=utf8(e.szExeFile);
    if (!known.count(proc_key(p))) {
      const std::wstring path=path_of(e.th32ProcessID);
      p.path=utf8(path); p.system=in_windows(path);
      if (!path.empty()) {const std::string o=inside(path,L"OriginalFilename"); if (!o.empty()) p.also.push_back(o);}
    }
    v.push_back(std::move(p));
  });
  return v;
}

proc proc_of(int pid) {
  proc p; p.pid=pid;
  const std::wstring path=path_of((DWORD)pid);
  if (path.empty()) {                        // an administrator's: at least its name
    HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    PROCESSENTRY32W e{}; e.dwSize=sizeof e;
    for (BOOL ok=s!=INVALID_HANDLE_VALUE&&Process32FirstW(s,&e);ok;ok=Process32NextW(s,&e)) if ((int)e.th32ProcessID==pid) p.name=utf8(e.szExeFile);
    if (s!=INVALID_HANDLE_VALUE) CloseHandle(s);
    p.system=true; return p;
  }
  p.path=utf8(path); p.name=p.path.substr(p.path.find_last_of("\\/")+1); p.system=in_windows(path);
  const std::string o=inside(path,L"OriginalFilename"); if (!o.empty()) p.also.push_back(o);
  return p;
}

std::string proc_end(const proc&p,bool) {
  HANDLE h=OpenProcess(PROCESS_TERMINATE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,(DWORD)p.pid);
  if (!h) return GetLastError()==ERROR_INVALID_PARAMETER?"":"it belongs to another user or runs as administrator";   // invalid: already gone
  std::string why;
  if (utf8(path_of(h))==p.path&&!TerminateProcess(h,1)&&WaitForSingleObject(h,0)!=WAIT_OBJECT_0) {
    DWORD code=STILL_ACTIVE;
    if (GetExitCodeProcess(h,&code)&&code==STILL_ACTIVE) why="Windows did not allow it";
  }
  CloseHandle(h);
  return why;
}

std::vector<open_app> open_apps() {
  std::set<DWORD> shown;
  EnumWindows(win_pid,(LPARAM)&shown);
  std::map<std::string,std::string> m;
  each([&](const PROCESSENTRY32W&e){
    const std::string n=utf8(e.szExeFile);
    if (m.count(n)||e.th32ProcessID==GetCurrentProcessId()) return;
    const std::wstring path=path_of(e.th32ProcessID);
    if (path.empty()||(in_windows(path)&&(!shown.count(e.th32ProcessID)||apps::system_name(apps::norm(n))))) return;
    m[n]=inside(path,L"FileDescription");
  });
  std::vector<open_app> v;
  for (auto&[n,d]:m) v.push_back({n,d});
  return v;
}
