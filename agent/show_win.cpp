// the window with the teacher's screen on windows, on a thread of its own. windows itself (wic)
// reads the jpeg pictures
#include "show.hpp"
#include "../common/show_proto.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr UINT END=WM_APP+1;
std::thread th;
std::atomic<HWND> win{nullptr};
std::atomic<bool> closed{true};              // by the student
std::mutex mu; std::condition_variable cv;   // started
int state=0;                                 // 0 not yet, 1 up, 2 not possible
std::mutex pm;                               // the picture
std::vector<uint8_t> px; int pw=0,ph=0;
bool asking=false;                           // the window's own thread

std::wstring wide(const char*s) {
  const int n=MultiByteToWideChar(CP_UTF8,0,s,-1,nullptr,0);
  std::wstring w((size_t)(n>0?n:1),L'\0');
  MultiByteToWideChar(CP_UTF8,0,s,-1,w.data(),n);
  w.resize(w.size()-1);
  return w;
}
void paint(HWND w) {
  PAINTSTRUCT ps;
  HDC dc=BeginPaint(w,&ps);
  RECT r;
  GetClientRect(w,&r);
  const int W=r.right,H=r.bottom;
  HBRUSH black=(HBRUSH)GetStockObject(BLACK_BRUSH);
  std::lock_guard<std::mutex> l(pm);
  if (!pw||W<=0||H<=0) {FillRect(dc,&r,black); EndPaint(w,&ps); return;}
  int iw=W,ih=MulDiv(W,ph,pw);
  if (ih>H) {ih=H; iw=MulDiv(H,pw,ph);}
  iw=std::max(1,iw); ih=std::max(1,ih);
  const int x=(W-iw)/2,y=(H-ih)/2;
  BITMAPINFO i{};
  i.bmiHeader.biSize=sizeof i.bmiHeader;
  i.bmiHeader.biWidth=pw; i.bmiHeader.biHeight=-ph;                  // top row first
  i.bmiHeader.biPlanes=1; i.bmiHeader.biBitCount=32;
  SetStretchBltMode(dc,HALFTONE);
  SetBrushOrgEx(dc,0,0,nullptr);
  StretchDIBits(dc,x,y,iw,ih,0,0,pw,ph,px.data(),&i,DIB_RGB_COLORS,SRCCOPY);
  for (RECT b:{RECT{0,0,W,y},RECT{0,y+ih,W,H},RECT{0,y,x,y+ih},RECT{x+iw,y,W,y+ih}}) if (b.right>b.left&&b.bottom>b.top) FillRect(dc,&b,black);
  EndPaint(w,&ps);
}
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
  switch (m) {
    case WM_PAINT: paint(w); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(w,nullptr,FALSE); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)b)->ptMinTrackSize={420,300}; return 0;
    case WM_CLOSE: {
      if (asking) return 0;
      asking=true;
      const std::wstring t=wide((std::string(SHOW_ASK)+"\n\n"+SHOW_MORE).c_str()),h=wide(SHOW_TITLE);
      const int r=MessageBoxW(w,t.c_str(),h.c_str(),MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2);
      asking=false;
      // the teacher may have ended it while the question was open
      if (r==IDYES&&IsWindow(w)) {closed=true; DestroyWindow(w);}
      return 0;
    }
    case END: DestroyWindow(w); return 0;
    case WM_DESTROY: win=nullptr; PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(w,m,a,b);
}
void run() {
  HINSTANCE me=GetModuleHandleW(nullptr);
  static const bool made=[&]{
    WNDCLASSW c{};
    c.lpfnWndProc=proc; c.hInstance=me; c.lpszClassName=L"ci_show";
    c.hCursor=LoadCursorW(nullptr,(LPCWSTR)IDC_ARROW);
    c.hIcon=LoadIconW(me,MAKEINTRESOURCEW(1));
    return RegisterClassW(&c)!=0;
  }();
  RECT r{0,0,1024,768};
  SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0);
  const int aw=r.right-r.left,ah=r.bottom-r.top,W=aw*3/4,H=ah*3/4;
  const std::wstring t=wide(SHOW_TITLE);
  HWND w=made?CreateWindowExW(WS_EX_APPWINDOW,L"ci_show",t.c_str(),WS_OVERLAPPEDWINDOW,r.left+(aw-W)/2,r.top+(ah-H)/2,W,H,nullptr,nullptr,me,nullptr):nullptr;
  {
    std::lock_guard<std::mutex> l(mu);
    state=w?1:2; win=w;
    if (w) closed=false;
  }
  cv.notify_all();
  if (!w) return;
  // in front once, then an ordinary window: windows lets a program in the background not take the front
  ShowWindow(w,SW_SHOWNOACTIVATE);
  SetWindowPos(w,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
  SetWindowPos(w,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
  SetForegroundWindow(w);
  MSG m;
  while (GetMessageW(&m,nullptr,0,0)>0) {TranslateMessage(&m); DispatchMessageW(&m);}
  win=nullptr;
}
// the thread of Show
template<class T> struct com {T* p=nullptr; ~com() {if (p) p->Release();} T** operator&() {return &p;} T* operator->() const {return p;}};
IWICImagingFactory* wic() {
  static IWICImagingFactory* f=[]{
    CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    IWICImagingFactory* x=nullptr;
    CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_IWICImagingFactory,(void**)&x);
    return x;
  }();
  return f;
}
}

std::string show_open() {
  show_close();
  if (!wic()) return "Windows cannot read jpeg pictures here";
  {std::lock_guard<std::mutex> l(pm); pw=ph=0; px.clear();}
  state=0;
  th=std::thread(run);
  std::unique_lock<std::mutex> l(mu);
  cv.wait(l,[]{return state!=0;});
  return state==1?"":"no window could be made";
}
bool show_picture(const char*jpg,size_t n) {
  IWICImagingFactory* f=wic();
  com<IWICStream> s; com<IWICBitmapDecoder> d; com<IWICBitmapFrameDecode> fr; com<IWICFormatConverter> c;
  UINT w=0,h=0;
  if (!f||FAILED(f->CreateStream(&s))||FAILED(s->InitializeFromMemory((BYTE*)jpg,(DWORD)n))||
      FAILED(f->CreateDecoderFromStream(s.p,nullptr,WICDecodeMetadataCacheOnDemand,&d))||FAILED(d->GetFrame(0,&fr))||
      FAILED(fr->GetSize(&w,&h))||!w||!h||w>(UINT)shp::MAX_SIDE||h>(UINT)shp::MAX_SIDE||FAILED(f->CreateFormatConverter(&c))||
      FAILED(c->Initialize(fr.p,GUID_WICPixelFormat32bppBGR,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))) return false;
  std::vector<uint8_t> b((size_t)w*h*4);
  if (FAILED(c->CopyPixels(nullptr,w*4,(UINT)b.size(),b.data()))) return false;
  {std::lock_guard<std::mutex> l(pm); px.swap(b); pw=(int)w; ph=(int)h;}
  if (HWND x=win) InvalidateRect(x,nullptr,FALSE);
  return true;
}
bool show_closed() {return closed;}
void show_close() {
  if (!th.joinable()) return;
  if (HWND w=win) PostMessageW(w,END,0,0);
  th.join();
  closed=true;
}
