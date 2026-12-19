#include "screens.hpp"
#include "screens_win.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

void real_pixels() {
  static const bool done=[]{
    // every monitor has its own zoom level: windows 10 1703 and newer can tell them apart
    using set_fn=BOOL(WINAPI*)(HANDLE);
    if (HMODULE u=GetModuleHandleW(L"user32.dll"))
      if (auto f=(set_fn)(void*)GetProcAddress(u,"SetProcessDpiAwarenessContext"))
        if (f((HANDLE)(LONG_PTR)-4)) return true;        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    return SetProcessDPIAware()!=0;
  }();
  (void)done;
}

std::vector<screen_info> list_screens() {
  real_pixels();
  std::vector<screen_info> v;
  EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR m,HDC,LPRECT,LPARAM p)->BOOL {
    MONITORINFOEXA i{};
    i.cbSize=sizeof i;
    if (!GetMonitorInfoA(m,&i)) return TRUE;
    std::string id=i.szDevice;               // \\.\DISPLAY1
    if (id.rfind("\\\\.\\",0)==0) id.erase(0,4);
    const RECT& r=i.rcMonitor;
    ((std::vector<screen_info>*)p)->push_back({id,r.left,r.top,r.right-r.left,r.bottom-r.top,(i.dwFlags&MONITORINFOF_PRIMARY)!=0});
    return TRUE;
  },(LPARAM)&v);
  sort_screens(v);
  return v;
}
