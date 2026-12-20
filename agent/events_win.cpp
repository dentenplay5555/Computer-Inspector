// windows: a hidden window hears that windows is closing, the event log says which programs
// crashed and whether the pc went off properly, and consent.exe runs while windows asks for an
// administrator. all of it works without administrator rights
#include "events.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winevt.h>
#include <wtsapi32.h>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

namespace {
std::string utf8(const std::wstring&w) {
  if (w.empty()) return "";
  const int n=WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);
  std::string s(n>0?n:0,'\0');
  if (n>0) WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),&s[0],n,nullptr,nullptr);
  return s;
}
// ---- event log
struct entry {int id=0; int64_t at=0; std::vector<std::wstring> text; std::vector<uint64_t> num;};
std::vector<char> render(EVT_HANDLE e,DWORD what,DWORD&n) {
  std::vector<char> b;
  EVT_HANDLE c=EvtCreateRenderContext(0,nullptr,what);
  if (!c) return b;
  DWORD used=0; n=0;
  EvtRender(c,e,EvtRenderEventValues,0,nullptr,&used,&n);
  if (used&&used<1024*1024) {
    b.resize(used);
    if (!EvtRender(c,e,EvtRenderEventValues,used,b.data(),&used,&n)) b.clear();
  }
  EvtClose(c);
  return b;
}
bool read(EVT_HANDLE e,entry&o) {
  DWORD n=0;
  std::vector<char> s=render(e,EvtRenderContextSystem,n);
  if (s.empty()||n<=EvtSystemTimeCreated) return false;
  const auto*v=reinterpret_cast<const EVT_VARIANT*>(s.data());
  if (v[EvtSystemEventID].Type==EvtVarTypeUInt16) o.id=v[EvtSystemEventID].UInt16Val;
  if (v[EvtSystemTimeCreated].Type==EvtVarTypeFileTime) o.at=(int64_t)(v[EvtSystemTimeCreated].FileTimeVal/10000)-11644473600000LL;
  std::vector<char> d=render(e,EvtRenderContextUser,n);
  if (d.empty()) return true;
  v=reinterpret_cast<const EVT_VARIANT*>(d.data());
  for (DWORD i=0;i<n;i++) {
    o.text.push_back(v[i].Type==EvtVarTypeString&&v[i].StringVal?v[i].StringVal:L"");
    o.num.push_back(v[i].Type==EvtVarTypeUInt32||v[i].Type==EvtVarTypeHexInt32?v[i].UInt32Val:v[i].Type==EvtVarTypeUInt64||v[i].Type==EvtVarTypeHexInt64?v[i].UInt64Val:0);
  }
  return true;
}
bool newest(const wchar_t*log,const wchar_t*query,entry&o) {
  EVT_HANDLE q=EvtQuery(nullptr,log,query,EvtQueryChannelPath|EvtQueryReverseDirection);
  if (!q) return false;
  EVT_HANDLE e=nullptr; DWORD n=0;
  const bool ok=EvtNext(q,1,&e,2000,0,&n)&&n==1&&read(e,o);
  if (e) EvtClose(e);
  EvtClose(q);
  return ok;
}
using told=std::function<void(const std::string&,const std::string&)>;
DWORD WINAPI on_crash(EVT_SUBSCRIBE_NOTIFY_ACTION a,PVOID ctx,EVT_HANDLE e) {
  entry x;
  if (a==EvtSubscribeActionDeliver&&read(e,x)&&!x.text.empty()&&!x.text[0].empty()) {
    const std::string name=utf8(x.text[0].substr(0,100));
    (*static_cast<const told*>(ctx))("app",name+(x.id==1002?" stopped responding":" crashed"));
  }
  return 0;
}
// ---- windows is closing
const told*tell=nullptr;                     // only its thread uses it
std::string how_down() {
  // the reason is logged just before. its type is in windows' own language
  entry x;
  if (!newest(L"System",L"*[System[Provider[@Name='User32'] and EventID=1074 and TimeCreated[timediff(@SystemTime) <= 300000]]]",x)||x.text.size()<5) return "off";
  std::wstring t=x.text[4];
  for (auto&c:t) if (c>=L'A'&&c<=L'Z') c=(wchar_t)(c+32);
  return t.find(L"restart")!=std::wstring::npos||t.find(L"reboot")!=std::wstring::npos||t.find(L"รีสตาร์")!=std::wstring::npos?"restart":"off";
}
LRESULT CALLBACK ev_proc(HWND w,UINT m,WPARAM a,LPARAM b) {
  if (m==WM_QUERYENDSESSION) return TRUE;
  if (m==WM_ENDSESSION) {
    if (a&&tell) {
      (*tell)((b&ENDSESSION_LOGOFF)?"signout":how_down(),"");
      Sleep(400);                            // it has to leave before windows ends this program
    }
    return 0;
  }
  return DefWindowProcW(w,m,a,b);
}
// ---- the administrator prompt
struct pr {DWORD pid; std::wstring name;};
std::vector<pr> mine() {                     // programs in this desktop session
  std::vector<pr> v;
  DWORD me=0; ProcessIdToSessionId(GetCurrentProcessId(),&me);
  WTS_PROCESS_INFOW*w=nullptr; DWORD n=0;
  if (!WTSEnumerateProcessesW(WTS_CURRENT_SERVER_HANDLE,0,1,&w,&n)) return v;
  for (DWORD i=0;i<n;i++) if (w[i].SessionId==me&&w[i].pProcessName) v.push_back({w[i].ProcessId,w[i].pProcessName});
  WTSFreeMemory(w);
  return v;
}
bool is_admin(DWORD pid) {                   // runs with more rights than this student's programs
  HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid),t=nullptr;
  if (!p) return GetLastError()==ERROR_ACCESS_DENIED;
  bool yes=false;
  if (OpenProcessToken(p,TOKEN_QUERY,&t)) {
    TOKEN_ELEVATION e{}; DWORD n=0;
    yes=GetTokenInformation(t,TokenElevation,&e,sizeof e,&n)&&e.TokenIsElevated;
    CloseHandle(t);
  } else yes=GetLastError()==ERROR_ACCESS_DENIED;
  CloseHandle(p);
  return yes;
}
class prompt {
public:
  void look(const told&say) {
    const std::vector<pr> now=mine();
    if (now.empty()) return;
    bool asks=false;
    for (auto&p:now) if (!_wcsicmp(p.name.c_str(),L"consent.exe")) asks=true;
    if (asks&&!open_) {
      open_=true; ended_=0; before_.clear();
      for (auto&p:now) before_.insert(p.pid);
      say("uac","asked");
    } else if (!asks&&open_) {open_=false; ended_=GetTickCount64();}
    if (!ended_) return;
    // what runs as administrator now and did not before. windows' own helpers are no answer
    static const std::set<std::wstring> own={L"conhost.exe",L"dllhost.exe",L"logonui.exe",L"dwm.exe",L"fontdrvhost.exe",L"taskhostw.exe"};
    for (auto&p:now) {
      std::wstring n=p.name; for (auto&c:n) if (c>=L'A'&&c<=L'Z') c=(wchar_t)(c+32);
      if (before_.count(p.pid)||own.count(n)||!is_admin(p.pid)) continue;
      ended_=0; say("uac","allowed "+utf8(p.name.substr(0,100)));
      return;
    }
    if (GetTickCount64()-ended_>3000) {ended_=0; say("uac","refused");}
  }
private:
  bool open_=false; ULONGLONG ended_=0; std::set<DWORD> before_;
};
}

bad_end last_bad_end() {
  entry x;
  if (!newest(L"System",L"*[System[Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=41 and TimeCreated[timediff(@SystemTime) <= 604800000]]]",x)) return {};
  // windows logs it while starting. from an earlier start: the last shutdown was a proper one
  FILETIME f; GetSystemTimeAsFileTime(&f);
  const int64_t now=(int64_t)((((uint64_t)f.dwHighDateTime<<32)|f.dwLowDateTime)/10000)-11644473600000LL;
  if (x.at<now-(int64_t)GetTickCount64()-300000) return {};
  bad_end b{x.at,""};
  if (!x.num.empty()&&x.num[0]) {char s[40]; std::snprintf(s,sizeof s,"blue screen 0x%llx",(unsigned long long)x.num[0]); b.what=s;}
  return b;
}
std::string pc_ending() {return "";}         // the window hears it first

void Events::start() {
  if (th_.joinable()) return;
  HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  th_=std::thread([this,ready]{
    MSG m; PeekMessageW(&m,nullptr,0,0,PM_NOREMOVE);     // makes the message queue
    id_=GetCurrentThreadId();
    SetEvent(ready);
    tell=&told_;
    WNDCLASSW c{};
    c.lpfnWndProc=ev_proc; c.hInstance=GetModuleHandleW(nullptr); c.lpszClassName=L"ci_events";
    RegisterClassW(&c);
    // never shown. not a message-only window: those are not told that windows is closing
    HWND w=CreateWindowExW(WS_EX_TOOLWINDOW,L"ci_events",L"",WS_POPUP,0,0,0,0,nullptr,nullptr,c.hInstance,nullptr);
    if (w) SetTimer(w,1,700,nullptr);
    EVT_HANDLE log=EvtSubscribe(nullptr,nullptr,L"Application",
      L"*[System[(Provider[@Name='Application Error'] and EventID=1000) or (Provider[@Name='Application Hang'] and EventID=1002)]]",
      nullptr,&told_,on_crash,EvtSubscribeToFutureEvents);
    prompt p;
    while (GetMessageW(&m,nullptr,0,0)>0) {
      if (m.message==WM_TIMER) p.look(told_);
      else DispatchMessageW(&m);
    }
    if (log) EvtClose(log);
    if (w) DestroyWindow(w);
    tell=nullptr;
  });
  WaitForSingleObject(ready,INFINITE);
  CloseHandle(ready);
}
void Events::stop() {
  if (!th_.joinable()) return;
  PostThreadMessageW(id_,WM_QUIT,0,0);
  th_.join();
}
