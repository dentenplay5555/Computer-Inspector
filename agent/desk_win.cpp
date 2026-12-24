// desktop notices and messages on windows. message boxes run on their own thread,
// so the agent never waits for the student to close them
#include "desk.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <mutex>
#include <thread>

namespace {
std::wstring wide(const std::string& s) {
  if (s.empty()) return std::wstring();
  int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0');
  if (n>0) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
std::atomic<int> open_msgs{0};
// in front of other windows. not MB_TOPMOST: windows ignores it without an error when the agent
// was started with an administrator's password in a student's session
constexpr UINT IN_FRONT=MB_OK|MB_ICONINFORMATION|MB_SYSTEMMODAL;

// ---- the banner: its own thread and window while it is shown
std::mutex ban_mu;
std::thread ban_th;
std::atomic<DWORD> ban_id{0};
std::wstring ban_text;

LRESULT CALLBACK ban_proc(HWND w,UINT m,WPARAM a,LPARAM b) {
  if (m==WM_PAINT) {
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(w,&ps);
    RECT r;
    GetClientRect(w,&r);
    HBRUSH br=CreateSolidBrush(RGB(176,32,32));
    FillRect(dc,&r,br);
    DeleteObject(br);
    HGDIOBJ old=SelectObject(dc,(HFONT)GetWindowLongPtrW(w,GWLP_USERDATA));
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,RGB(255,255,255));
    DrawTextW(dc,ban_text.c_str(),-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    SelectObject(dc,old);
    EndPaint(w,&ps);
    return 0;
  }
  if (m==WM_NCHITTEST) return HTCAPTION;     // can be dragged out of the way
  if (m==WM_CLOSE) return 0;                 // but not closed (alt+f4)
  return DefWindowProcW(w,m,a,b);
}
void ban_run(HANDLE ready) {
  MSG msg;
  PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE);          // makes the message queue
  ban_id=GetCurrentThreadId();
  SetEvent(ready);
  HINSTANCE in=GetModuleHandleW(nullptr);
  WNDCLASSW c{};
  c.lpfnWndProc=ban_proc; c.hInstance=in; c.lpszClassName=L"ci_banner"; c.hCursor=LoadCursor(nullptr,IDC_ARROW);
  RegisterClassW(&c);
  HDC s=GetDC(nullptr);
  int dpi=GetDeviceCaps(s,LOGPIXELSY);
  HFONT f=CreateFontW(-MulDiv(10,dpi,72),0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
  HGDIOBJ old=SelectObject(s,f);
  SIZE z{};
  GetTextExtentPoint32W(s,ban_text.c_str(),(int)ban_text.size(),&z);
  SelectObject(s,old);
  ReleaseDC(nullptr,s);
  int w=z.cx+z.cy*2,h=z.cy*3/2;
  HWND wn=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"ci_banner",L"Computer Inspector",WS_POPUP,
    (GetSystemMetrics(SM_CXSCREEN)-w)/2,0,w,h,nullptr,nullptr,in,nullptr);
  if (wn) {
    SetWindowLongPtrW(wn,GWLP_USERDATA,(LONG_PTR)f);
    ShowWindow(wn,SW_SHOWNOACTIVATE);
    InvalidateRect(wn,nullptr,TRUE);
    SetTimer(wn,1,2000,nullptr);             // stays in front of windows that are also "on top"
  }
  while (GetMessageW(&msg,nullptr,0,0)>0) {
    if (msg.message==WM_TIMER&&wn) SetWindowPos(wn,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    DispatchMessageW(&msg);
  }
  if (wn) DestroyWindow(wn);
  DeleteObject(f);
}
}

void desk_banner(const std::string& text) {
  try {
    std::lock_guard<std::mutex> lock(ban_mu);
    if (ban_th.joinable()) {
      if (!text.empty()&&wide(text)==ban_text) return;   // already shown
      PostThreadMessageW(ban_id,WM_QUIT,0,0);
      ban_th.join();
    }
    if (text.empty()) return;
    ban_text=wide(text);
    HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    ban_th=std::thread(ban_run,ready);
    WaitForSingleObject(ready,INFINITE);
    CloseHandle(ready);
  } catch (...) {}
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
      const UINT how=IN_FRONT;
      if (f) f(nullptr,x.c_str(),t.c_str(),how,0,10000);
      else MessageBoxW(nullptr,x.c_str(),t.c_str(),how);
      open=false;
    }).detach();
  } catch (...) {}
}

std::string desk_message(const std::string& title,const std::string& text) {
  try {
    if (open_msgs>=3) return "busy";
    std::wstring t=wide(title),x=wide(text);
    open_msgs++;
    std::thread([t,x]{
      MessageBoxW(nullptr,x.c_str(),t.c_str(),IN_FRONT|MB_SETFOREGROUND);
      open_msgs--;
    }).detach();
    return "";
  } catch (...) {
    return "error";
  }
}

std::string desk_power(bool reboot) {
  // every user may shut down, but the right is off until a program turns it on
  HANDLE tok=nullptr;
  if (!OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY,&tok)) return "no access token";
  TOKEN_PRIVILEGES p{};
  p.PrivilegeCount=1;
  p.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
  bool ok=LookupPrivilegeValueW(nullptr,L"SeShutdownPrivilege",&p.Privileges[0].Luid)
    &&AdjustTokenPrivileges(tok,FALSE,&p,0,nullptr,nullptr)&&GetLastError()==ERROR_SUCCESS;
  CloseHandle(tok);
  if (!ok) return "this Windows user may not shut down the computer";
  // force: a program that asks about unsaved work would otherwise keep the computer on
  if (InitiateSystemShutdownExW(nullptr,nullptr,0,TRUE,reboot,
      SHTDN_REASON_MAJOR_OTHER|SHTDN_REASON_MINOR_OTHER|SHTDN_REASON_FLAG_PLANNED)) return "";
  const DWORD e=GetLastError();
  return e==ERROR_SHUTDOWN_IN_PROGRESS?"":"Windows error "+std::to_string(e);
}
