// mouse and keyboard in an x11 session through the xtest extension
#include "input_linux.hpp"
#include "x11_monitor.hpp"
#include <X11/extensions/XTest.h>
#include <cstdlib>
#include <linux/input-event-codes.h>

namespace {
class x11_input: public input_sink {
public:
  ~x11_input() override {if (d_) XCloseDisplay(d_);}
  bool open() {
    x11_quiet();
    d_=XOpenDisplay(nullptr);
    int a,b,c,e;
    if (!d_||!XTestQueryExtension(d_,&a,&b,&c,&e)) return false;
    area_=x11_monitor(d_);
    return area_.w>1&&area_.h>1;
  }
  bool ok() override {return true;}          // xlib itself ends a program whose session is gone
  void move(int x,int y) override {
    const int w=area_.w&~1,h=area_.h&~1;     // the picture has an even size (feed_x11.cpp)
    XTestFakeMotionEvent(d_,DefaultScreen(d_),area_.x+(int)(((int64_t)x*(w-1)+32767)/65535),
      area_.y+(int)(((int64_t)y*(h-1)+32767)/65535),CurrentTime);
    XFlush(d_);
  }
  void button(int code,bool down) override {
    const unsigned b=code==BTN_LEFT?1:code==BTN_MIDDLE?2:code==BTN_RIGHT?3:code==BTN_SIDE?8:9;
    XTestFakeButtonEvent(d_,b,down,CurrentTime);
    XFlush(d_);
  }
  void wheel(int dx,int dy) override {
    notch(dy,ry_,4,5);
    notch(dx,rx_,7,6);
    XFlush(d_);
  }
  void key(int code,bool down) override {
    XTestFakeKeyEvent(d_,(unsigned)code+8,down,CurrentTime);
    XFlush(d_);
  }
private:
  void notch(int v,int& rest,unsigned more,unsigned less) {     // x11 has a button for each direction
    rest+=v;
    for (;std::abs(rest)>=120;rest+=rest>0?-120:120) {
      const unsigned b=rest>0?more:less;
      XTestFakeButtonEvent(d_,b,True,CurrentTime);
      XTestFakeButtonEvent(d_,b,False,CurrentTime);
    }
  }
  Display* d_=nullptr;
  x11_area area_;
  int rx_=0,ry_=0;
};
}

std::unique_ptr<input_sink> make_x11_input() {
  auto i=std::make_unique<x11_input>();
  if (!i->open()) return nullptr;
  return i;
}
