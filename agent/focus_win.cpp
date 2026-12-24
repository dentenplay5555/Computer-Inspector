// focus mode on windows: other windows are minimized
#include "focus.hpp"
#include "common/apps.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>
#include <cstdlib>

namespace {
std::string id_of(HWND w) {return std::to_string((unsigned long long)(uintptr_t)w);}
HWND win_of(const std::string&s) {return (HWND)(uintptr_t)std::strtoull(s.c_str(),nullptr,10);}
BOOL CALLBACK inner(HWND w,LPARAM a) {        // the app inside a store app's frame
  DWORD p=0,frame=0; GetWindowThreadProcessId(w,&p); GetWindowThreadProcessId(GetAncestor(w,GA_ROOT),&frame);
  if (p==frame) return TRUE;
  *reinterpret_cast<DWORD*>(a)=p; return FALSE;
}
BOOL CALLBACK each(HWND w,LPARAM a) {
  if (!IsWindowVisible(w)||IsIconic(w)) return TRUE;
  int cloak=0;                               // on another desktop, or a store app that sleeps
  if (SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloak,sizeof cloak))&&cloak) return TRUE;
  RECT r{};
  const LONG x=GetWindowLongW(w,GWL_EXSTYLE);
  if (!GetWindowRect(w,&r)||r.right-r.left<40||r.bottom-r.top<40||(x&WS_EX_TRANSPARENT)) return TRUE;
  if ((x&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE))&&(r.right-r.left<500||r.bottom-r.top<350)) return TRUE;   // tray menus and notices
  reinterpret_cast<std::vector<HWND>*>(a)->push_back(w);
  return TRUE;
}
}
std::string focus_cannot() {return "";}
void focus_left() {}
std::vector<fwin> focus_windows() {
  std::vector<HWND> all; std::vector<fwin> v;
  EnumWindows(each,(LPARAM)&all);
  static std::map<DWORD,std::pair<HWND,proc>> seen;   // reading a program's file is slow
  std::map<DWORD,std::pair<HWND,proc>> now;
  std::set<HWND> had;
  for (HWND w:all) {
    HWND top=GetAncestor(w,GA_ROOTOWNER);
    if (top&&IsWindowVisible(top)&&!IsIconic(top)) w=top;   // its dialogs go with it
    if (!had.insert(w).second) continue;
    DWORD pid=0; GetWindowThreadProcessId(w,&pid);
    wchar_t k[64]=L""; GetClassNameW(w,k,64);
    if (wcscmp(k,L"ApplicationFrameWindow")==0) EnumChildWindows(w,inner,(LPARAM)&pid);
    if (!pid) continue;
    auto n=now.find(pid);
    if (n==now.end()) {
      auto i=seen.find(pid);
      // a pid can be used again, but not while its window is there
      n=now.emplace(pid,i!=seen.end()&&i->second.first==w?i->second:std::make_pair(w,proc_of((int)pid))).first;
    }
    v.push_back({id_of(w),n->second.second});
  }
  seen=std::move(now);
  return v;
}
void focus_hide(const fwin&w) {ShowWindowAsync(win_of(w.id),SW_SHOWMINNOACTIVE);}
void focus_show(const fwin&w) {
  HWND h=win_of(w.id); DWORD pid=0;
  if (IsWindow(h)&&IsIconic(h)&&GetWindowThreadProcessId(h,&pid)) ShowWindowAsync(h,SW_SHOWNOACTIVATE);
}
