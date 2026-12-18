// desktop notices on windows: a small message box on its own thread, so the agent never waits
#include "desk.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <thread>

namespace {
std::wstring wide(const std::string& s) {
  if (s.empty()) return std::wstring();
  int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0');
  if (n>0) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
}

void desk_notify(const std::string& title,const std::string& text) {
  try {
    std::wstring t=wide(title),x=wide(text);
    static std::atomic<bool> open{false};
    if (open.exchange(true)) return;         // one at a time: repeated viewing must not pile them up
    std::thread([t,x]{
      // closes itself after 10 s. user32 has had this call since xp, but no header declares it
      using timed_box=int (WINAPI*)(HWND,LPCWSTR,LPCWSTR,UINT,WORD,DWORD);
      HMODULE u=GetModuleHandleW(L"user32.dll");
      auto f=u?reinterpret_cast<timed_box>(reinterpret_cast<void*>(GetProcAddress(u,"MessageBoxTimeoutW"))):nullptr;
      const UINT how=MB_OK|MB_ICONINFORMATION|MB_TOPMOST;
      if (f) f(nullptr,x.c_str(),t.c_str(),how,0,10000);
      else MessageBoxW(nullptr,x.c_str(),t.c_str(),how);
      open=false;
    }).detach();
  } catch (...) {}
}
