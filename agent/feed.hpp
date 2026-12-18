#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "nv12.hpp"

// the picture being sent (linux). the feeds below fill it, video_linux.cpp encodes it
struct canvas {
  int w=0,h=0;                               // always even
  std::vector<uint8_t> px;                   // bgrx, w*4 bytes a line
  int y0=0,y1=0;                             // lines y0..y1-1 changed since the last encoded picture
  // a new size: everything is new. false if it stays as it was
  bool size(int W,int H) {
    W&=~1; H&=~1;
    if (W==w&&H==h) return false;
    w=W; h=H;
    px.assign((size_t)w*h*4,0);
    y0=0; y1=h;
    return true;
  }
  void touch(int a,int b) {
    if (a>=b) return;
    if (y0>=y1) {y0=a; y1=b;}
    else {y0=std::min(y0,a); y1=std::max(y1,b);}
  }
};

class screen_feed {
public:
  enum class got {fresh,same,unavailable};   // unavailable: cannot be read now, try again later
  virtual ~screen_feed()=default;
  virtual bool open(int fps,canvas& c,crew& k,std::string& why)=0;   // also takes the first picture
  virtual got take(canvas& c,crew& k)=0;     // does not wait
  virtual std::string name() const=0;
};
std::unique_ptr<screen_feed> make_wayland_feed();   // nullptr: this session cannot do it
std::unique_ptr<screen_feed> make_x11_feed();

// --monitor: which one to show, by its name (empty: the first on wayland, the primary on x11)
void set_monitor(const std::string& name);
const std::string& wanted_monitor();
