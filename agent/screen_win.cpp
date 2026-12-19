// screen capture on windows with gdi: all monitors together, copied from the desktop's dc
#include "screen.hpp"
#include "screens_win.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

bool grab(std::vector<uint8_t>& rgb,int& w,int& h) {
  real_pixels();
  w=GetSystemMetrics(SM_CXVIRTUALSCREEN);
  h=GetSystemMetrics(SM_CYVIRTUALSCREEN);
  if (w<=0||h<=0) return false;
  HDC screen=GetDC(nullptr);
  if (!screen) return false;
  HDC mem=CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth=w;
  bi.bmiHeader.biHeight=-h;                  // negative: top row first
  bi.bmiHeader.biPlanes=1;
  bi.bmiHeader.biBitCount=32;
  bi.bmiHeader.biCompression=BI_RGB;
  void* bits=nullptr;
  HBITMAP bmp=mem?CreateDIBSection(screen,&bi,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
  bool ok=false;
  if (bmp&&bits) {
    HGDIOBJ old=SelectObject(mem,bmp);
    ok=BitBlt(mem,0,0,w,h,screen,GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),SRCCOPY)!=0;
    GdiFlush();
    if (ok) {
      const uint8_t* p=(const uint8_t*)bits;
      rgb.resize((size_t)w*h*3);
      for (size_t i=0,n=(size_t)w*h;i<n;i++) {   // bgra -> rgb
        rgb[3*i]=p[4*i+2]; rgb[3*i+1]=p[4*i+1]; rgb[3*i+2]=p[4*i];
      }
    }
    SelectObject(mem,old);
  }
  if (bmp) DeleteObject(bmp);
  if (mem) DeleteDC(mem);
  ReleaseDC(nullptr,screen);
  return ok;                                 // false e.g. in session 0 (a service)
}
