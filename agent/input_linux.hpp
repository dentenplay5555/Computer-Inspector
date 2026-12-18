#pragma once
#include <memory>
// what input_linux.cpp drives: the wayland or the x11 session. buttons and keys as linux
// counts them (linux/input-event-codes.h). called by one thread at a time
class input_sink {
public:
  virtual ~input_sink()=default;
  virtual bool ok()=0;                       // false: the session ended, make a new one
  virtual void move(int x,int y)=0;          // 0..65535 across and down the monitor being sent
  virtual void button(int code,bool down)=0;
  virtual void wheel(int dx,int dy)=0;       // 120 = one notch; right and up are positive
  virtual void key(int code,bool down)=0;
};
std::unique_ptr<input_sink> make_wayland_input();   // nullptr: this session cannot do it
std::unique_ptr<input_sink> make_x11_input();
