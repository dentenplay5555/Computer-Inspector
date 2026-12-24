#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "screens.hpp"
// drawing on the student's screen: the teacher draws in the full-resolution view, and the lines
// show in a see-through window over that monitor that the mouse goes through. they go away when
// the view ends or another monitor is chosen (draw.cpp; draw_win.cpp; draw_posix.cpp with
// draw_mac.mm and draw_linux.cpp)

// what the window is told, one line each:
//   s <id> <rrggbb> <width>     a new line; width in thousandths of the monitor's height
//   p <id> <x> <y> [<x> <y>...] more of it; x and y from 0 to 10000 of the monitor
//   u <id>                      take one away
//   c                           take all away
bool draw_supported();                       // this agent can do it at all
std::string draw_on(const screen_info& s);   // "" when the window is up, else why not. at most 3 s
void draw_line(const std::string& l);        // nothing if it is not up
void draw_off();
bool draw_is_on();

#ifndef _WIN32
int draw_main(const std::vector<std::string>& a);   // agent --draw-window <id> <x> <y> <w> <h>: the window itself
#endif

// the lines themselves, kept by the window
class sketch {
public:
  // 0: nothing to show, 1: more of what is there (paint_new), 2: all of it again (paint_all)
  int feed(const std::string& line);
  // px: premultiplied 0xAARRGGBB, 0 is see-through
  void paint_all(uint32_t* px,int w,int h,int stride);
  void paint_new(uint32_t* px,int w,int h,int stride);
  bool empty() const {return all_.empty();}
private:
  struct stroke {uint32_t id=0,rgb=0; int width=4; std::vector<int16_t> p; size_t done=0;};   // done: points painted
  void paint(const stroke& s,size_t from,uint32_t* px,int w,int h,int stride) const;
  std::vector<stroke> all_;
  size_t points_=0;
};
