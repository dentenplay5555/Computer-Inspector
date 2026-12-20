#pragma once
#include <string>
// what the agent shows on the student's own desktop (desk_posix.cpp, desk_win.cpp)

// a short notice that goes away by itself; returns at once, never throws
void desk_notify(const std::string& title,const std::string& text);

// says who is watching until called with "": a banner on top of everything on windows and
// macos, a notification that stays on linux
void desk_banner(const std::string& text);
#ifdef __APPLE__
int banner_main();                         // agent --banner-window: the banner itself (banner_mac.mm)
#endif

// host control. returns "" when done, else why not; never throws
// the teacher's message in a window that stays until the student closes it (at most 3 open
// at once: then "busy"). returns as soon as the window is up
std::string desk_message(const std::string& title,const std::string& text);
// shuts down (or restarts) this computer now; open programs are closed. at most 3 s
std::string desk_power(bool reboot);
