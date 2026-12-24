// the icon beside the clock. its own thread with a window that is never shown
#include "tray.hpp"
#include "desk.hpp"
#include "launch.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <mutex>
#include <thread>

namespace {
constexpr UINT CLICK=WM_APP+1,CHANGED=WM_APP+2;
std::mutex mu;
std::string url;                             // what is wanted
bool news=false;
HWND win=nullptr;
// only the icon's thread:
bool there=false;
UINT bar_new=0;                              // the taskbar was started again
HICON pic=nullptr;

HICON icon(int n,bool dot) {
  const auto v=tray_art(n,dot);
  BITMAPV5HEADER h{}; h.bV5Size=sizeof h; h.bV5Width=n; h.bV5Height=-n; h.bV5Planes=1; h.bV5BitCount=32; h.bV5Compression=BI_BITFIELDS;
  h.bV5RedMask=0xff0000; h.bV5GreenMask=0xff00; h.bV5BlueMask=0xff; h.bV5AlphaMask=0xff000000;
  void*p=nullptr;
  HDC dc=GetDC(nullptr);
  HBITMAP c=CreateDIBSection(dc,reinterpret_cast<BITMAPINFO*>(&h),DIB_RGB_COLORS,&p,nullptr,0);
  ReleaseDC(nullptr,dc);
  if (!c) return nullptr;
  memcpy(p,v.data(),v.size()*4);
  HBITMAP m=CreateBitmap(n,n,1,1,nullptr);
  ICONINFO i{}; i.fIcon=TRUE; i.hbmMask=m; i.hbmColor=c;
  HICON r=CreateIconIndirect(&i);
  DeleteObject(c); DeleteObject(m);
  return r;
}
void show(HWND w) {
  std::string u; bool dot;
  {std::lock_guard<std::mutex> l(mu); u=url; dot=news;}
  NOTIFYICONDATAW d{}; d.cbSize=sizeof d; d.hWnd=w; d.uID=1;
  KillTimer(w,1);
  if (u.empty()) {if (there) Shell_NotifyIconW(NIM_DELETE,&d); there=false; return;}
  HICON was=pic;
  pic=icon(GetSystemMetrics(SM_CXSMICON),dot);
  d.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP; d.uCallbackMessage=CLICK; d.hIcon=pic;
  lstrcpynW(d.szTip,dot?L"สอบถามคุณครู: มีคำตอบใหม่\nAsk the teacher: new reply":L"สอบถามคุณครู\nAsk the teacher",128);
  // at sign-in the taskbar may not be there yet: tried again
  if (there) there=Shell_NotifyIconW(NIM_MODIFY,&d);
  if (!there) there=Shell_NotifyIconW(NIM_ADD,&d);
  if (!there) SetTimer(w,1,3000,nullptr);
  if (was) DestroyIcon(was);
}
void open() {
  std::string u;
  {std::lock_guard<std::mutex> l(mu); u=url;}
  // as administrator the browser would be one too: the address only
  if (!u.empty()&&!open_url(u)) desk_notify("Computer Inspector","กรุณาเปิดที่อยู่นี้ในเบราว์เซอร์ / Please open this address in the browser:\n"+u);
}
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
  if (m==CHANGED||m==WM_TIMER) {show(w); return 0;}
  if (bar_new&&m==bar_new) {there=false; show(w); return 0;}
  if (m==WM_CLOSE) return 0;
  if (m==CLICK) {
    if (b==WM_LBUTTONUP) open();
    else if (b==WM_RBUTTONUP) {
      HMENU k=CreatePopupMenu();
      AppendMenuW(k,MF_STRING,1,L"สอบถามคุณครู / Ask the teacher");
      SetMenuDefaultItem(k,1,FALSE);
      POINT p; GetCursorPos(&p);
      SetForegroundWindow(w);                // or the menu stays when somewhere else is clicked
      const int c=TrackPopupMenu(k,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,p.x,p.y,0,w,nullptr);
      PostMessageW(w,WM_NULL,0,0);
      DestroyMenu(k);
      if (c==1) open();
    }
    return 0;
  }
  return DefWindowProcW(w,m,a,b);
}
void run() {
  WNDCLASSW c{}; c.lpfnWndProc=proc; c.hInstance=GetModuleHandleW(nullptr); c.lpszClassName=L"ci_tray";
  RegisterClassW(&c);
  // not a message-only window: those are not told that the taskbar was started again
  HWND w=CreateWindowExW(WS_EX_TOOLWINDOW,L"ci_tray",L"Computer Inspector",WS_POPUP,0,0,0,0,nullptr,nullptr,c.hInstance,nullptr);
  if (!w) return;
  bar_new=RegisterWindowMessageW(L"TaskbarCreated");
  // an agent with an administrator's rights gets these from the student's taskbar only when allowed
  ChangeWindowMessageFilterEx(w,CLICK,MSGFLT_ALLOW,nullptr);
  ChangeWindowMessageFilterEx(w,bar_new,MSGFLT_ALLOW,nullptr);
  {std::lock_guard<std::mutex> l(mu); win=w;}
  show(w);
  MSG g;
  while (GetMessageW(&g,nullptr,0,0)>0) DispatchMessageW(&g);
}
}
void tray(const std::string&u,bool n) {
  std::lock_guard<std::mutex> l(mu);
  if (u==url&&n==news) return;
  url=u; news=n;
  static bool started=false;
  if (!started) {if (u.empty()) return; started=true; std::thread(run).detach(); return;}
  if (win) SendNotifyMessageW(win,CHANGED,0,0);
}
