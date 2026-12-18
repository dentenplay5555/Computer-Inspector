// the teacher's mouse and keyboard on linux: checks, what is held down, and which session to use
#include "input.hpp"
#include "input_linux.hpp"
#include "screen_wayland.hpp"
#include <linux/input-event-codes.h>
#include <map>
#include <mutex>
#include <set>

namespace {
std::mutex mu;
std::unique_ptr<input_sink> sink;
std::set<int> keys,buttons;                  // held down by the teacher, in linux codes

std::unique_ptr<input_sink> make_sink() {
#ifdef HAVE_WAYLAND_FEED
  if (on_wayland()) return make_wayland_input();
#endif
#ifdef HAVE_X11_FEED
  if (!on_wayland()) return make_x11_input();
#endif
  return nullptr;
}
bool ready() {
  if (sink&&!sink->ok()) {sink.reset(); keys.clear(); buttons.clear();}
  if (!sink) sink=make_sink();
  return sink!=nullptr;
}
// set 1 scan code -> linux key. up to f12 they are the same numbers
int key_code(int scan) {
  static const std::map<int,int> other={
    {0x45,KEY_PAUSE},{0x64,KEY_F13},{0x65,KEY_F14},{0x66,KEY_F15},{0x67,KEY_F16},{0x68,KEY_F17},{0x69,KEY_F18},
    {0x6A,KEY_F19},{0x6B,KEY_F20},{0x6C,KEY_F21},{0x6D,KEY_F22},{0x6E,KEY_F23},{0x76,KEY_F24},
    {0x70,KEY_KATAKANAHIRAGANA},{0x73,KEY_RO},{0x79,KEY_HENKAN},{0x7B,KEY_MUHENKAN},{0x7D,KEY_YEN},{0x7E,KEY_KPCOMMA},
    {0xE045,KEY_NUMLOCK},{0xE01C,KEY_KPENTER},{0xE01D,KEY_RIGHTCTRL},{0xE035,KEY_KPSLASH},{0xE037,KEY_SYSRQ},
    {0xE038,KEY_RIGHTALT},{0xE046,KEY_PAUSE},{0xE047,KEY_HOME},{0xE048,KEY_UP},{0xE049,KEY_PAGEUP},
    {0xE04B,KEY_LEFT},{0xE04D,KEY_RIGHT},{0xE04F,KEY_END},{0xE050,KEY_DOWN},{0xE051,KEY_PAGEDOWN},
    {0xE052,KEY_INSERT},{0xE053,KEY_DELETE},{0xE05B,KEY_LEFTMETA},{0xE05C,KEY_RIGHTMETA},{0xE05D,KEY_COMPOSE},
    {0xE020,KEY_MUTE},{0xE02E,KEY_VOLUMEDOWN},{0xE030,KEY_VOLUMEUP},{0xE022,KEY_PLAYPAUSE},
    {0xE019,KEY_NEXTSONG},{0xE010,KEY_PREVIOUSSONG},{0xE024,KEY_STOPCD}};
  auto it=other.find(scan);
  if (it!=other.end()) return it->second;
  return scan>0&&scan<=KEY_F12&&scan!=0x54&&scan!=0x55?scan:0;
}
}

bool input_supported() {static const bool ok=make_sink()!=nullptr; return ok;}

void input_move(int x,int y) {
  std::lock_guard<std::mutex> l(mu);
  if (ready()) sink->move(x,y);
}
void input_button(int b,bool down) {
  static const int CODE[5]={BTN_LEFT,BTN_MIDDLE,BTN_RIGHT,BTN_SIDE,BTN_EXTRA};
  if (b<0||b>4) return;
  std::lock_guard<std::mutex> l(mu);
  if (!ready()) return;
  if (down?!buttons.insert(CODE[b]).second:!buttons.erase(CODE[b])) return;   // only what the teacher pressed
  sink->button(CODE[b],down);
}
void input_wheel(int dx,int dy) {
  std::lock_guard<std::mutex> l(mu);
  if (ready()) sink->wheel(dx,dy);
}
void input_key(int scan,bool down) {
  const int k=key_code(scan);
  if (!k) return;
  std::lock_guard<std::mutex> l(mu);
  if (!ready()) return;
  // again while held: the program with the focus repeats held keys by itself
  if (down?!keys.insert(k).second:!keys.erase(k)) return;
  sink->key(k,down);
}
void input_release() {
  std::lock_guard<std::mutex> l(mu);
  if (sink&&sink->ok()) {
    for (int k:keys) sink->key(k,false);
    for (int b:buttons) sink->button(b,false);
  }
  keys.clear(); buttons.clear();
  sink.reset();                              // the next time starts with the keyboard layout set then
}
