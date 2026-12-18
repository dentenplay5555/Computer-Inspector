// desktop notices on windows: a small message box on its own thread, so the agent never waits
#include "desk.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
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
    // on top, but without taking the keyboard from what the student is doing
    std::thread([t,x]{MessageBoxW(nullptr,x.c_str(),t.c_str(),MB_OK|MB_ICONINFORMATION|MB_TOPMOST);}).detach();
  } catch (...) {}
}
