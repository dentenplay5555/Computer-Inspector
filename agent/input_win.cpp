// mouse and keyboard through SendInput. windows does not let a normal program type into
// windows that run as administrator, nor into the lock screen and admin prompts
#include "input.hpp"
#include "screens.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mutex>
#include <set>

namespace {
std::mutex mu;
std::set<int> keys,buttons;                // held down by the teacher

void mouse(DWORD flags,LONG x=0,LONG y=0,DWORD data=0) {
  INPUT i{};
  i.type=INPUT_MOUSE;
  i.mi.dx=x; i.mi.dy=y; i.mi.dwFlags=flags; i.mi.mouseData=data; i.mi.dwExtraInfo=(ULONG_PTR)INPUT_TAG;
  SendInput(1,&i,sizeof i);
}
void button(int b,bool down) {
  // SendInput means the physical button: undo a swap made for left-handed use
  if (GetSystemMetrics(SM_SWAPBUTTON)&&(b==0||b==2)) b=2-b;
  switch (b) {
    case 0: mouse(down?MOUSEEVENTF_LEFTDOWN:MOUSEEVENTF_LEFTUP); break;
    case 1: mouse(down?MOUSEEVENTF_MIDDLEDOWN:MOUSEEVENTF_MIDDLEUP); break;
    case 2: mouse(down?MOUSEEVENTF_RIGHTDOWN:MOUSEEVENTF_RIGHTUP); break;
    case 3: mouse(down?MOUSEEVENTF_XDOWN:MOUSEEVENTF_XUP,0,0,XBUTTON1); break;
    case 4: mouse(down?MOUSEEVENTF_XDOWN:MOUSEEVENTF_XUP,0,0,XBUTTON2); break;
  }
}
void key(int scan,bool down) {
  INPUT i{};
  i.type=INPUT_KEYBOARD;
  i.ki.wScan=(WORD)(scan&0xFF);
  i.ki.dwFlags=KEYEVENTF_SCANCODE|((scan>>8)==0xE0?KEYEVENTF_EXTENDEDKEY:0)|(down?0:KEYEVENTF_KEYUP);
  i.ki.dwExtraInfo=(ULONG_PTR)INPUT_TAG;
  SendInput(1,&i,sizeof i);
}
}

bool input_supported() {return true;}

void input_move(int x,int y) {
  // the picture has an even size, the screen may have one more line or column (video_win.cpp)
  const auto v=list_screens();
  const screen_info* s=pick_screen(v);
  const int X=GetSystemMetrics(SM_XVIRTUALSCREEN),Y=GetSystemMetrics(SM_YVIRTUALSCREEN),
    VW=GetSystemMetrics(SM_CXVIRTUALSCREEN),VH=GetSystemMetrics(SM_CYVIRTUALSCREEN);
  if (!s||s->w<2||s->h<2||VW<2||VH<2) return;
  const int W=s->w,H=s->h;
  const LONGLONG px=s->x-X+((LONGLONG)x*((W&~1)-1)+32767)/65535,py=s->y-Y+((LONGLONG)y*((H&~1)-1)+32767)/65535;
  // counted over all monitors together. windows turns this back into a pixel with v*VW/65536:
  // aim at the middle of it
  std::lock_guard<std::mutex> l(mu);
  mouse(MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK,(LONG)((px*65536+32768)/VW),(LONG)((py*65536+32768)/VH));
}
void input_button(int b,bool down) {
  if (b<0||b>4) return;
  std::lock_guard<std::mutex> l(mu);
  if (down) buttons.insert(b);
  else if (!buttons.erase(b)) return;      // only what the teacher pressed
  button(b,down);
}
void input_wheel(int dx,int dy) {
  std::lock_guard<std::mutex> l(mu);
  if (dy) mouse(MOUSEEVENTF_WHEEL,0,0,(DWORD)dy);
  if (dx) mouse(MOUSEEVENTF_HWHEEL,0,0,(DWORD)dx);
}
void input_key(int scan,bool down) {
  const int hi=scan>>8,lo=scan&0xFF;
  if ((hi!=0&&hi!=0xE0)||lo==0||lo>0x7F) return;
  std::lock_guard<std::mutex> l(mu);
  if (down) keys.insert(scan);             // again while held: the key repeats
  else if (!keys.erase(scan)) return;
  key(scan,down);
}
void input_release() {
  std::lock_guard<std::mutex> l(mu);
  for (int k:keys) key(k,false);
  for (int b:buttons) button(b,false);
  keys.clear(); buttons.clear();
}
