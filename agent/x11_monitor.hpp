#pragma once
#include <X11/Xlib.h>
// where the monitor to show lies on the x11 desktop (--monitor, else the primary one, else everything)
struct x11_area {int x=0,y=0,w=0,h=0;};
x11_area x11_monitor(Display* d);
void x11_quiet();                            // x errors must not end the program
