#pragma once
#include <cstdint>
#include <string>
// the classroom lock: a cover over every monitor, and the student's mouse and keyboard do
// nothing. programs keep running underneath (lock_win.cpp; lock_posix.cpp with lock_mac.mm
// and lock_linux.cpp)

// "" when the cover is up, else why not. at most 3 s. text: the teacher's words under the
// padlock, may be empty. other words than before: the cover is taken away and comes again
std::string lock_on(const std::string& text);
bool lock_has_text();                        // whether this agent can show them (linux: needs pango)
void lock_off();
bool lock_is_on();                           // also false when it ended by itself
// the teacher's mouse and keyboard work on this computer now: on windows and macos they go
// through the cover, and the teacher sees the desktop without it
void lock_teacher(bool on);

#ifndef _WIN32
int lock_main(const std::string& text);      // agent --lock-window <text>: the cover itself
int lock_pid();                              // its process, 0: not locked
#endif

// the padlock and the words, in the middle of w x h pixels (0x00RRGGBB, stride in pixels)
void lock_draw(uint32_t* px,int w,int h,int stride,const std::string& text);
// the system's own fonts: text in letters of size pixels, centered, from the top of a (w x h
// shades, all 0 before). false: it did not all fit
bool lock_text(const std::string& text,int w,int h,int size,uint8_t* a);
