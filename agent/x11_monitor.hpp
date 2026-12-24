#pragma once
#include <X11/Xlib.h>
#include "screens.hpp"
// where the monitor to show lies on the x11 desktop (screens.hpp; everything if there is no list)
struct x11_area {int x=0,y=0,w=0,h=0;};
x11_area x11_monitor(Display* d);
std::vector<screen_info> x11_screens(Display* d);
void x11_quiet();                            // x errors must not end the program
