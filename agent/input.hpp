#pragma once
// marks these events as the teacher's: the classroom lock lets only them through (windows, macos)
constexpr unsigned INPUT_TAG=0x43496E73;

// the teacher's mouse and keyboard on this computer, while remote control is on.
// may be called from any thread. whatever is held down is let go by input_release()
bool input_supported();                    // this system can do it (input_stub.cpp: no)
#ifdef __APPLE__
bool input_allowed();                      // the student's macos lets us; if not, it asks them
#else
inline bool input_allowed() {return true;}
#endif
void input_move(int x,int y);              // 0..65535 across and down the picture being sent
void input_button(int b,bool down);        // 0 left, 1 middle, 2 right, 3 back, 4 forward
void input_wheel(int dx,int dy);           // 120 = one notch; right and up are positive
void input_key(int scan,bool down);        // set 1 scan code, 0xE0xx for the extended keys
void input_release();
