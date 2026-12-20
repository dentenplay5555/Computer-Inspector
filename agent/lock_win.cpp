// the classroom lock on windows: a window on top of every monitor, and low-level hooks that
// swallow the student's mouse and keyboard. everything goes away with the agent's process.
// ctrl+alt+del and win+l belong to windows itself and cannot be taken away from a program
#include "lock.hpp"
#include "input.hpp"
#include "screens.hpp"
#include "screens_win.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
struct cover {HWND w=nullptr; int W=0,H=0; std::vector<uint32_t> px;};
std::mutex mu;                               // lock_on and lock_off, one at a time
std::thread th;
std::atomic<DWORD> id{0};
std::atomic<bool> on{false},teacher{false};
// the lock thread's own
std::vector<std::unique_ptr<cover>> covers;
std::vector<screen_info> made_for;
std::string words;                           // changed only while that thread does not run
HWND before=nullptr;                         // the window the student was using

bool ours(ULONG_PTR tag) {return tag==(ULONG_PTR)INPUT_TAG;}
// key and button releases of what was held when the lock came go through, or they would stay
// pressed. what the hooks swallowed never counts as held
LRESULT CALLBACK on_key(int code,WPARAM a,LPARAM b) {
  if (code!=HC_ACTION) return CallNextHookEx(nullptr,code,a,b);
  const auto* k=(const KBDLLHOOKSTRUCT*)b;
  const bool up=(k->flags&LLKHF_UP)!=0;
  if (ours(k->dwExtraInfo)||(up&&(GetAsyncKeyState((int)k->vkCode)&0x8000))) return CallNextHookEx(nullptr,code,a,b);
  return 1;
}
LRESULT CALLBACK on_mouse(int code,WPARAM a,LPARAM b) {
  if (code!=HC_ACTION) return CallNextHookEx(nullptr,code,a,b);
  const auto* m=(const MSLLHOOKSTRUCT*)b;
  auto held=[](int vk){return (GetAsyncKeyState(vk)&0x8000)!=0;};
  const bool up=(a==WM_LBUTTONUP&&held(VK_LBUTTON))||(a==WM_RBUTTONUP&&held(VK_RBUTTON))||(a==WM_MBUTTONUP&&held(VK_MBUTTON))||
    (a==WM_XBUTTONUP&&held(HIWORD(m->mouseData)==XBUTTON1?VK_XBUTTON1:VK_XBUTTON2));
  if (ours(m->dwExtraInfo)||up) return CallNextHookEx(nullptr,code,a,b);
  return 1;
}

LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
  switch (m) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc=BeginPaint(w,&ps);
      if (auto* c=(const cover*)GetWindowLongPtrW(w,GWLP_USERDATA)) {
        BITMAPINFO i{};
        i.bmiHeader.biSize=sizeof i.bmiHeader;
        i.bmiHeader.biWidth=c->W; i.bmiHeader.biHeight=-c->H;        // top row first
        i.bmiHeader.biPlanes=1; i.bmiHeader.biBitCount=32;
        SetDIBitsToDevice(dc,0,0,(DWORD)c->W,(DWORD)c->H,0,0,0,(UINT)c->H,c->px.data(),&i,DIB_RGB_COLORS);
      }
      EndPaint(w,&ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SETCURSOR: SetCursor(nullptr); return TRUE;
    case WM_CLOSE: return 0;
    case WM_POINTERDOWN: case WM_POINTERUPDATE: case WM_POINTERUP: return 0;   // touch and pen end here
  }
  return DefWindowProcW(w,m,a,b);
}
void clear() {
  for (auto& c:covers) if (c->w) DestroyWindow(c->w);
  covers.clear();
}
void through(bool yes) {                     // clicks go to what is underneath
  for (auto& c:covers) {
    const LONG_PTR s=GetWindowLongPtrW(c->w,GWL_EXSTYLE);
    SetWindowLongPtrW(c->w,GWL_EXSTYLE,yes?s|WS_EX_TRANSPARENT:s&~(LONG_PTR)WS_EX_TRANSPARENT);
  }
}
bool make() {
  clear();
  made_for=list_screens();
  for (const auto& s:made_for) {
    auto c=std::make_unique<cover>();
    c->W=s.w; c->H=s.h;
    c->px.resize((size_t)s.w*s.h);
    lock_draw(c->px.data(),s.w,s.h,s.w,words);
    c->w=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED,L"ci_lock",L"Computer Inspector",WS_POPUP,
      s.x,s.y,s.w,s.h,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!c->w) return false;
    SetWindowLongPtrW(c->w,GWLP_USERDATA,(LONG_PTR)c.get());
    SetLayeredWindowAttributes(c->w,0,255,LWA_ALPHA);
    // the teacher sees the desktop underneath (WDA_EXCLUDEFROMCAPTURE, windows 10 2004 and
    // newer; on older ones the teacher sees the cover)
    SetWindowDisplayAffinity(c->w,0x11);
    ShowWindow(c->w,SW_SHOWNOACTIVATE);
    covers.push_back(std::move(c));
  }
  through(teacher);
  return !covers.empty();
}
bool same(const std::vector<screen_info>& a,const std::vector<screen_info>& b) {
  if (a.size()!=b.size()) return false;
  for (size_t i=0;i<a.size();i++) if (a[i].x!=b[i].x||a[i].y!=b[i].y||a[i].w!=b[i].w||a[i].h!=b[i].h) return false;
  return true;
}
bool foreign(HWND w) {
  DWORD p=0;
  GetWindowThreadProcessId(w,&p);
  return p!=GetCurrentProcessId();
}
// a program that has the keyboard focus could still read keys in other ways. an open start
// menu does not give the front away, and it and the taskbar lie above every other window
void take_focus() {
  if (covers.empty()) return;
  auto have=[]{
    HWND f=GetForegroundWindow();
    for (auto& c:covers) if (c->w==f) return true;
    return false;
  };
  if (have()) return;
  HWND f=GetForegroundWindow();
  char name[64]="";
  if (f) GetClassNameA(f,name,sizeof name);
  const bool menu=std::string(name)=="Windows.UI.Core.CoreWindow";   // start, search, notifications
  if (f&&foreign(f)&&!menu) before=f;
  if (!menu&&SetForegroundWindow(covers[0]->w)&&have()) return;
  // esc closes the menu. else: windows lets only the program with the newest input come to the
  // front, so a key that means nothing. it works once this thread has passed it on: next round
  INPUT i[2]{};
  for (auto& k:i) {k.type=INPUT_KEYBOARD; k.ki.wVk=menu?VK_ESCAPE:0xE8; k.ki.dwExtraInfo=(ULONG_PTR)INPUT_TAG;}
  i[1].ki.dwFlags=KEYEVENTF_KEYUP;
  SendInput(2,i,sizeof(INPUT));
}
void give_back() {
  if (before&&IsWindow(before)) SetForegroundWindow(before);
}
void stay_on_top() {
  for (auto& c:covers)
    for (HWND w=GetWindow(c->w,GW_HWNDPREV);w;w=GetWindow(w,GW_HWNDPREV))
      if (IsWindowVisible(w)&&foreign(w)) {  // the agent's own banner may stay above it
        SetWindowPos(c->w,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        break;
      }
}

void run(HANDLE ready,std::string* why) {
  MSG m;
  PeekMessageW(&m,nullptr,0,0,PM_NOREMOVE);  // makes the message queue
  id=GetCurrentThreadId();
  real_pixels();
  SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);     // windows drops a hook that answers late
  HINSTANCE in=GetModuleHandleW(nullptr);
  WNDCLASSW c{};
  c.lpfnWndProc=proc; c.hInstance=in; c.lpszClassName=L"ci_lock";
  RegisterClassW(&c);
  before=nullptr;
  HHOOK k=nullptr,p=nullptr;
  auto hook=[&]{
    HHOOK k2=SetWindowsHookExW(WH_KEYBOARD_LL,on_key,in,0),p2=SetWindowsHookExW(WH_MOUSE_LL,on_mouse,in,0);
    if (k2) {if (k) UnhookWindowsHookEx(k); k=k2;}
    if (p2) {if (p) UnhookWindowsHookEx(p); p=p2;}
  };
  if (!make()) *why="no desktop to cover (error "+std::to_string(GetLastError())+")";
  else {
    hook();
    if (!k||!p) *why="cannot block the mouse and keyboard (error "+std::to_string(GetLastError())+")";
  }
  const bool ok=why->empty();
  on=ok;
  if (ok&&!teacher) take_focus();
  SetEvent(ready);                           // why is not touched after this
  if (ok) {
    SetTimer(nullptr,0,100,nullptr);
    bool was=teacher;
    int n=0;
    while (GetMessageW(&m,nullptr,0,0)>0) {
      if (m.message==WM_TIMER&&!m.hwnd) {
        if (teacher!=was) {
          was=!was;
          through(was);
          if (was) give_back();
        }
        if (!was) take_focus();
        if (++n%5==0) {
          const auto now=list_screens();
          if (!now.empty()&&!same(now,made_for)) make();
          stay_on_top();
        }
        if (n%100==0) hook();                // in case windows dropped them after all
        continue;
      }
      DispatchMessageW(&m);
    }
  }
  on=false;
  if (k) UnhookWindowsHookEx(k);
  if (p) UnhookWindowsHookEx(p);
  HWND f=GetForegroundWindow();
  bool mine=false;
  for (auto& x:covers) mine=mine||x->w==f;
  if (ok&&mine) give_back();
  clear();
}
}

bool lock_has_text() {return true;}
bool lock_text(const std::string& text,int w,int h,int size,uint8_t* a) {
  std::wstring s((size_t)MultiByteToWideChar(CP_UTF8,0,text.data(),(int)text.size(),nullptr,0),L'\0');
  MultiByteToWideChar(CP_UTF8,0,text.data(),(int)text.size(),s.data(),(int)s.size());
  BITMAPINFO i{};
  i.bmiHeader.biSize=sizeof i.bmiHeader;
  i.bmiHeader.biWidth=w; i.bmiHeader.biHeight=-h;
  i.bmiHeader.biPlanes=1; i.bmiHeader.biBitCount=32;
  void* bits=nullptr;
  HDC dc=CreateCompatibleDC(nullptr);
  HBITMAP b=CreateDIBSection(dc,&i,DIB_RGB_COLORS,&bits,nullptr,0);
  if (!dc||!b||!bits) {if (b) DeleteObject(b); if (dc) DeleteDC(dc); return true;}
  // leelawadee ui: the system's own letters for thai, and it has latin ones
  HFONT f=CreateFontW(-size,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
    ANTIALIASED_QUALITY,DEFAULT_PITCH|FF_SWISS,L"Leelawadee UI");
  HGDIOBJ b0=SelectObject(dc,b),f0=SelectObject(dc,f);
  SetTextColor(dc,RGB(255,255,255));
  SetBkMode(dc,TRANSPARENT);
  constexpr UINT HOW=DT_CENTER|DT_WORDBREAK|DT_NOPREFIX|DT_EDITCONTROL;   // the last: also breaks a word too long for a line
  RECT need{0,0,w,0},all{0,0,w,h};
  DrawTextW(dc,s.c_str(),(int)s.size(),&need,HOW|DT_CALCRECT);
  const bool fits=need.right-need.left<=w&&need.bottom<=h;
  DrawTextW(dc,s.c_str(),(int)s.size(),&all,HOW);
  GdiFlush();
  for (size_t k=0;k<(size_t)w*h;k++) a[k]=((const uint8_t*)bits)[k*4+1];
  SelectObject(dc,f0); SelectObject(dc,b0);
  DeleteObject(f); DeleteObject(b); DeleteDC(dc);
  return fits;
}

std::string lock_on(const std::string& text) {
  std::lock_guard<std::mutex> l(mu);
  if (on) {
    if (words==text) return "";
    PostThreadMessageW(id,WM_QUIT,0,0);
  }
  if (th.joinable()) th.join();
  words=text;
  std::string why;
  HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  if (!ready) return "error";
  th=std::thread(run,ready,&why);
  WaitForSingleObject(ready,INFINITE);
  CloseHandle(ready);
  return why;
}
void lock_off() {
  std::lock_guard<std::mutex> l(mu);
  if (!th.joinable()) return;
  PostThreadMessageW(id,WM_QUIT,0,0);
  th.join();
}
bool lock_is_on() {return on;}
void lock_teacher(bool x) {
  if (teacher.exchange(x)!=x&&on) PostThreadMessageW(id,WM_TIMER,0,0);   // look now, not at the next tick
}
