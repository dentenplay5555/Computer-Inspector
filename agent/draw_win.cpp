// the drawing window on windows: a layered window over that monitor with see-through pixels,
// which the mouse goes through. it has a thread of its own
#include "draw.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <future>
#include <mutex>
#include <thread>

namespace {
constexpr UINT WM_LINES=WM_APP+1;
std::mutex mu;                               // draw_on, draw_off and draw_line, one at a time
std::thread th;
DWORD id=0;
std::string on_id;                           // the monitor it is on
std::atomic<bool> up{false};
std::mutex qmu;                              // guards queue
std::deque<std::string> queue;

void run(screen_info s,std::promise<std::string>* told) {
  MSG m;
  PeekMessageW(&m,nullptr,0,0,PM_NOREMOVE);  // now it has a message queue
  WNDCLASSW c{};
  c.lpfnWndProc=DefWindowProcW;
  c.hInstance=GetModuleHandleW(nullptr);
  c.lpszClassName=L"ci_draw";
  RegisterClassW(&c);                        // again: fails, and the first one stays
  HWND w=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,L"ci_draw",
    L"Computer Inspector",WS_POPUP,s.x,s.y,s.w,s.h,nullptr,nullptr,c.hInstance,nullptr);
  BITMAPINFO i{};
  i.bmiHeader.biSize=sizeof i.bmiHeader;
  i.bmiHeader.biWidth=s.w; i.bmiHeader.biHeight=-s.h;                // top row first
  i.bmiHeader.biPlanes=1; i.bmiHeader.biBitCount=32;
  void* bits=nullptr;
  HDC dc=CreateCompatibleDC(nullptr);
  HBITMAP bmp=dc?CreateDIBSection(dc,&i,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
  HGDIOBJ old=bmp?SelectObject(dc,bmp):nullptr;
  sketch sk;
  int todo=2;
  auto show=[&]{
    if (todo==2) sk.paint_all((uint32_t*)bits,s.w,s.h,s.w); else sk.paint_new((uint32_t*)bits,s.w,s.h,s.w);
    todo=0;
    POINT at{s.x,s.y},from{0,0};
    SIZE z{s.w,s.h};
    BLENDFUNCTION b{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    return UpdateLayeredWindow(w,nullptr,&at,&z,dc,&from,0,&b,ULW_ALPHA)!=0;
  };
  const bool ok=w&&bmp&&show();
  if (ok) {
    ShowWindow(w,SW_SHOWNOACTIVATE);
    up=true;
  }
  told->set_value(ok?"":"windows does not show the drawing window");
  if (ok) {
    UINT_PTR paint=0;                        // a paint is coming: 60 a second at most
    const UINT_PTR top=SetTimer(nullptr,0,1000,nullptr);
    while (GetMessageW(&m,nullptr,0,0)>0) {
      if (m.message==WM_LINES) {
        std::deque<std::string> q;
        {std::lock_guard<std::mutex> l(qmu); q.swap(queue);}
        for (const auto& x:q) todo=std::max(todo,sk.feed(x));
        if (todo&&!paint) paint=SetTimer(nullptr,0,15,nullptr);
      } else if (m.message==WM_TIMER&&!m.hwnd&&m.wParam==paint&&paint) {
        KillTimer(nullptr,paint);
        paint=0;
        if (todo) show();
      } else if (m.message==WM_TIMER&&!m.hwnd&&m.wParam==top)
        SetWindowPos(w,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);   // something newer may lie on top
      else DispatchMessageW(&m);
    }
    KillTimer(nullptr,top);
    if (paint) KillTimer(nullptr,paint);
  }
  up=false;
  if (w) DestroyWindow(w);
  if (old) SelectObject(dc,old);
  if (bmp) DeleteObject(bmp);
  if (dc) DeleteDC(dc);
}
void stop() {
  if (!th.joinable()) return;
  PostThreadMessageW(id,WM_QUIT,0,0);
  th.join();
  std::lock_guard<std::mutex> l(qmu);
  queue.clear();
}
}

bool draw_supported() {return true;}
std::string draw_on(const screen_info& s) {
  std::lock_guard<std::mutex> l(mu);
  if (up&&on_id==s.id) return "";
  stop();
  if (s.w<1||s.h<1||s.w>16384||s.h>16384) return "that monitor is gone";
  std::promise<std::string> told;
  auto answer=told.get_future();
  th=std::thread(run,s,&told);
  id=GetThreadId((HANDLE)th.native_handle());
  const std::string why=answer.get();
  on_id=s.id;
  if (!why.empty()) stop();
  return why;
}
void draw_line(const std::string& line) {
  std::lock_guard<std::mutex> l(mu);
  if (!up) return;
  {std::lock_guard<std::mutex> q(qmu); queue.push_back(line);}
  PostThreadMessageW(id,WM_LINES,0,0);
}
void draw_off() {
  std::lock_guard<std::mutex> l(mu);
  stop();
}
bool draw_is_on() {return up;}
