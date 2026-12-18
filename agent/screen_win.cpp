// screen capture on windows with gdi: the primary monitor, copied from the desktop's dc
#include "screen.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

bool grab(std::vector<uint8_t>& rgb,int& w,int& h) {
  // without this, windows scales the screen down for us and the copy only covers part of it
  static const bool dpi_aware=SetProcessDPIAware()!=0;
  (void)dpi_aware;
  w=GetSystemMetrics(SM_CXSCREEN);
  h=GetSystemMetrics(SM_CYSCREEN);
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
    ok=BitBlt(mem,0,0,w,h,screen,0,0,SRCCOPY)!=0;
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
  return ok;                                 // false e.g. on the lock screen or in session 0
}
