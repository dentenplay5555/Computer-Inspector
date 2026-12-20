// the teacher's mouse and keyboard on macos, as system events. needs the accessibility
// permission for the app that starts the agent
#include "input.hpp"
#include "screens.hpp"
#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <IOKit/hidsystem/IOHIDParameter.h>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

namespace {
std::mutex mu;
std::set<int> keys,buttons;                  // held down by the teacher: mac key codes, our button numbers
CGPoint at={0,0};                            // where the teacher last put the pointer
bool placed=false;                           // they did
int clicks=0,click_b=-1;                     // for double and triple clicks
CGPoint click_at={0,0};
int64_t click_ms=0;

int64_t now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
CGEventSourceRef source() {
  static CGEventSourceRef s=[]{
    CGEventSourceRef n=CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    // the student's own mouse and keyboard keep working right after one of these events
    if (n) CGEventSourceSetLocalEventsSuppressionInterval(n,0);
    if (n) CGEventSourceSetUserData(n,(int64_t)INPUT_TAG);
    return n;
  }();
  return s;
}
constexpr int SHIFT=0x38,RSHIFT=0x3C,CTRL=0x3B,RCTRL=0x3E,OPT=0x3A,ROPT=0x3D,CMD=0x37,RCMD=0x36,CAPS=0x39;

bool is_mod(int k) {return k==SHIFT||k==RSHIFT||k==CTRL||k==RCTRL||k==OPT||k==ROPT||k==CMD||k==RCMD;}
// the modifiers held here; the second part says left or right, as a real keyboard does
CGEventFlags held() {
  static const struct {int key; uint64_t flag;} M[]={
    {SHIFT,kCGEventFlagMaskShift|NX_DEVICELSHIFTKEYMASK},{RSHIFT,kCGEventFlagMaskShift|NX_DEVICERSHIFTKEYMASK},
    {CTRL,kCGEventFlagMaskControl|NX_DEVICELCTLKEYMASK},{RCTRL,kCGEventFlagMaskControl|NX_DEVICERCTLKEYMASK},
    {OPT,kCGEventFlagMaskAlternate|NX_DEVICELALTKEYMASK},{ROPT,kCGEventFlagMaskAlternate|NX_DEVICERALTKEYMASK},
    {CMD,kCGEventFlagMaskCommand|NX_DEVICELCMDKEYMASK},{RCMD,kCGEventFlagMaskCommand|NX_DEVICERCMDKEYMASK}};
  uint64_t f=0;
  for (const auto& m:M) if (keys.count(m.key)) f|=m.flag;
  return (CGEventFlags)f;
}
void post(CGEventRef e) {
  if (!e) return;
  constexpr uint64_t MODS=kCGEventFlagMaskShift|kCGEventFlagMaskControl|kCGEventFlagMaskAlternate|kCGEventFlagMaskCommand|0xFF;
  // the rest (caps lock, "from the arrow keys") stays as the system set it
  CGEventSetFlags(e,(CGEventFlags)(((uint64_t)CGEventGetFlags(e)&~MODS)|held()));
  CGEventPost(kCGHIDEventTap,e);
  CFRelease(e);
}
CGPoint where() {
  if (placed) return at;
  CGPoint p={0,0};
  if (CGEventRef e=CGEventCreate(nullptr)) {p=CGEventGetLocation(e); CFRelease(e);}
  return p;
}
CGMouseButton cg_button(int b) {
  static const int N[5]={kCGMouseButtonLeft,kCGMouseButtonCenter,kCGMouseButtonRight,3,4};
  return (CGMouseButton)N[b];
}
void button(int b,bool down) {
  const CGPoint p=where();
  if (down) {
    const int64_t t=now_ms();
    const bool again=b==click_b&&t-click_ms<500&&std::abs(p.x-click_at.x)<5&&std::abs(p.y-click_at.y)<5;
    clicks=again?clicks+1:1;
    click_b=b; click_ms=t; click_at=p;
  }
  const CGEventType type=b==0?(down?kCGEventLeftMouseDown:kCGEventLeftMouseUp):
    b==2?(down?kCGEventRightMouseDown:kCGEventRightMouseUp):(down?kCGEventOtherMouseDown:kCGEventOtherMouseUp);
  CGEventRef e=CGEventCreateMouseEvent(source(),type,p,cg_button(b));
  if (e) CGEventSetIntegerValueField(e,kCGMouseEventClickState,b==click_b?clicks:1);
  post(e);
}
// caps lock is a switch inside the keyboard driver, a key event does not turn it
void caps_lock() {
  io_service_t sv=IOServiceGetMatchingService(0,IOServiceMatching(kIOHIDSystemClass));
  if (!sv) return;
  io_connect_t c=0;
  if (IOServiceOpen(sv,mach_task_self(),kIOHIDParamConnectType,&c)==KERN_SUCCESS) {
    bool on=false;
    if (IOHIDGetModifierLockState(c,kIOHIDCapsLockState,&on)==KERN_SUCCESS) IOHIDSetModifierLockState(c,kIOHIDCapsLockState,!on);
    IOServiceClose(c);
  }
  IOObjectRelease(sv);
}
void key(int k,bool down,bool again=false) {
  CGEventRef e=CGEventCreateKeyboardEvent(source(),(CGKeyCode)k,down);
  if (!e) return;
  if (is_mod(k)) CGEventSetType(e,kCGEventFlagsChanged);
  if (again) CGEventSetIntegerValueField(e,kCGKeyboardEventAutorepeat,1);
  post(e);
}
// set 1 scan code -> mac key code (the place on the keyboard, not the letter); -1: there is none
int key_code(int scan) {
  static const std::map<int,int> M={
    {0x01,0x35},{0x02,0x12},{0x03,0x13},{0x04,0x14},{0x05,0x15},{0x06,0x17},{0x07,0x16},{0x08,0x1A},{0x09,0x1C},
    {0x0A,0x19},{0x0B,0x1D},{0x0C,0x1B},{0x0D,0x18},{0x0E,0x33},{0x0F,0x30},                  // esc 1..0 - = backspace tab
    {0x10,0x0C},{0x11,0x0D},{0x12,0x0E},{0x13,0x0F},{0x14,0x11},{0x15,0x10},{0x16,0x20},{0x17,0x22},{0x18,0x1F},
    {0x19,0x23},{0x1A,0x21},{0x1B,0x1E},{0x1C,0x24},{0x1D,CTRL},                              // q..p [ ] enter
    {0x1E,0x00},{0x1F,0x01},{0x20,0x02},{0x21,0x03},{0x22,0x05},{0x23,0x04},{0x24,0x26},{0x25,0x28},{0x26,0x25},
    {0x27,0x29},{0x28,0x27},{0x29,0x32},{0x2A,SHIFT},{0x2B,0x2A},                             // a..l ; ' ` backslash
    {0x2C,0x06},{0x2D,0x07},{0x2E,0x08},{0x2F,0x09},{0x30,0x0B},{0x31,0x2D},{0x32,0x2E},{0x33,0x2B},{0x34,0x2F},
    {0x35,0x2C},{0x36,RSHIFT},{0x37,0x43},{0x38,OPT},{0x39,0x31},{0x3A,CAPS},                 // z..m , . / * space
    {0x3B,0x7A},{0x3C,0x78},{0x3D,0x63},{0x3E,0x76},{0x3F,0x60},{0x40,0x61},{0x41,0x62},{0x42,0x64},{0x43,0x65},
    {0x44,0x6D},{0x57,0x67},{0x58,0x6F},{0x45,0x71},{0x46,0x6B},                              // f1..f12, pause and scroll lock (f15, f14)
    {0x47,0x59},{0x48,0x5B},{0x49,0x5C},{0x4A,0x4E},{0x4B,0x56},{0x4C,0x57},{0x4D,0x58},{0x4E,0x45},{0x4F,0x53},
    {0x50,0x54},{0x51,0x55},{0x52,0x52},{0x53,0x41},                                          // number pad
    {0x56,0x0A},{0x70,0x68},{0x73,0x5E},{0x79,0x68},{0x7B,0x66},{0x7D,0x5D},{0x7E,0x5F},      // iso and japanese keys
    {0xE045,0x47},{0xE01C,0x4C},{0xE01D,RCTRL},{0xE035,0x4B},{0xE037,0x69},{0xE038,ROPT},     // num lock is "clear"
    {0xE047,0x73},{0xE048,0x7E},{0xE049,0x74},{0xE04B,0x7B},{0xE04D,0x7C},{0xE04F,0x77},{0xE050,0x7D},{0xE051,0x79},
    {0xE052,0x72},{0xE053,0x75},{0xE05B,CMD},{0xE05C,RCMD},{0xE05D,0x6E}};
  auto it=M.find(scan);
  return it==M.end()?-1:it->second;
}
}

bool input_supported() {return true;}
bool input_allowed() {
  if (AXIsProcessTrusted()) return true;
  // the system's own question, with a button that opens the right settings
  const void* k[]={kAXTrustedCheckOptionPrompt};
  const void* v[]={kCFBooleanTrue};
  CFDictionaryRef o=CFDictionaryCreate(nullptr,k,v,1,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
  const bool ok=AXIsProcessTrustedWithOptions(o);
  CFRelease(o);
  return ok;
}

void input_move(int x,int y) {
  // events count in points; aim at the middle of the pixel of the picture
  const auto v=list_screens();
  const screen_info* s=pick_screen(v);
  if (!s||s->w<2||s->h<2) return;
  const CGRect r=CGDisplayBounds((CGDirectDisplayID)std::stoul(s->id));
  const int W=s->w&~1,H=s->h&~1;
  const double px=(double)(((int64_t)x*(W-1)+32767)/65535),py=(double)(((int64_t)y*(H-1)+32767)/65535);
  std::lock_guard<std::mutex> l(mu);
  const CGPoint p={r.origin.x+(px+0.5)*r.size.width/W,r.origin.y+(py+0.5)*r.size.height/H};
  const CGPoint was=where();
  at=p; placed=true;
  // with a button down a move is a drag, or programs do not follow it
  const int b=buttons.empty()?-1:*buttons.begin();
  const CGEventType type=b<0?kCGEventMouseMoved:b==0?kCGEventLeftMouseDragged:b==2?kCGEventRightMouseDragged:kCGEventOtherMouseDragged;
  CGEventRef e=CGEventCreateMouseEvent(source(),type,p,b<0?kCGMouseButtonLeft:cg_button(b));
  if (e) {
    CGEventSetIntegerValueField(e,kCGMouseEventDeltaX,(int64_t)p.x-(int64_t)was.x);
    CGEventSetIntegerValueField(e,kCGMouseEventDeltaY,(int64_t)p.y-(int64_t)was.y);
  }
  post(e);
}
void input_button(int b,bool down) {
  if (b<0||b>4) return;
  std::lock_guard<std::mutex> l(mu);
  if (down?!buttons.insert(b).second:!buttons.erase(b)) return;   // only what the teacher pressed
  button(b,down);
}
void input_wheel(int dx,int dy) {
  std::lock_guard<std::mutex> l(mu);
  // 120 is 100 pixels in the teacher's browser; here left is positive
  post(CGEventCreateScrollWheelEvent(source(),kCGScrollEventUnitPixel,2,dy*5/6,-dx*5/6));
}
void input_key(int scan,bool down) {
  const int k=key_code(scan);
  if (k<0) return;
  std::lock_guard<std::mutex> l(mu);
  if (k==CAPS) {
    if (!down) keys.erase(k);
    else if (keys.insert(k).second) caps_lock();
    return;
  }
  const bool again=down&&keys.count(k);      // still held: the key repeats
  if (again&&is_mod(k)) return;
  if (down) keys.insert(k);
  else if (!keys.erase(k)) return;
  key(k,down,again);
}
void input_release() {
  std::lock_guard<std::mutex> l(mu);
  const std::set<int> k=keys,b=buttons;
  for (int x:b) {buttons.erase(x); button(x,false);}
  for (int x:k) {keys.erase(x); if (x!=CAPS) key(x,false);}
  placed=false; clicks=0; click_b=-1;
}
