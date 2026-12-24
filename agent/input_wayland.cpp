// a virtual pointer and keyboard in the wayland session (hyprland, sway and others). no
// special rights are needed
#include "input_linux.hpp"
#include "wayland_link.hpp"
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"
#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

namespace {
uint32_t ms() {
  using namespace std::chrono;
  return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
class wayland_input: public input_sink {
public:
  ~wayland_input() override {
    if (vk_) zwp_virtual_keyboard_v1_destroy(vk_);
    if (vp_) zwlr_virtual_pointer_v1_destroy(vp_);
    if (l_.dpy) wl_display_roundtrip(l_.dpy);      // everything has arrived before the connection ends
    xkb_state_unref(st_);
    xkb_keymap_unref(map_);
    xkb_context_unref(ctx_);
  }
  bool open() {
    if (!l_.open()) return false;
    auto* pm=(zwlr_virtual_pointer_manager_v1*)l_.bind(&zwlr_virtual_pointer_manager_v1_interface,2);
    auto* km=(zwp_virtual_keyboard_manager_v1*)l_.bind(&zwp_virtual_keyboard_manager_v1_interface,1);
    seat_=(wl_seat*)l_.bind(&wl_seat_interface,1);
    mon_=l_.pick();
    if (!pm||!km||!seat_||!mon_) return false;
    vp_=zwlr_virtual_pointer_manager_v1_get_version(pm)>=2
      ?zwlr_virtual_pointer_manager_v1_create_virtual_pointer_with_output(pm,seat_,mon_->out)
      :zwlr_virtual_pointer_manager_v1_create_virtual_pointer(pm,seat_);
    if (!keymap()) return false;
    vk_=zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(km,seat_);
    if (!send_keymap()) return false;
    mods();
    return wl_display_roundtrip(l_.dpy)>=0;
  }
  bool ok() override {return pump()&&!mon_->gone;}
  void move(int x,int y) override {
    // the middle of the pixel meant, whichever way the compositor rounds. the picture has an even size
    const int64_t w=mon_->w,h=mon_->h;
    if (w<2||h<2) return;
    const int64_t px=(x*((w&~1)-1)+32767)/65535,py=(y*((h&~1)-1)+32767)/65535;
    zwlr_virtual_pointer_v1_motion_absolute(vp_,ms(),(uint32_t)(2*px+1),(uint32_t)(2*py+1),(uint32_t)(2*w),(uint32_t)(2*h));
    done();
  }
  void button(int code,bool down) override {
    zwlr_virtual_pointer_v1_button(vp_,ms(),(uint32_t)code,down?1:0);
    done();
  }
  void wheel(int dx,int dy) override {
    axis(0,-dy,ry_);                         // wayland: down is positive
    axis(1,dx,rx_);
    done();
  }
  void key(int code,bool down) override {
    zwp_virtual_keyboard_v1_key(vk_,ms(),(uint32_t)code,down?1:0);
    xkb_state_update_key(st_,(xkb_keycode_t)code+8,down?XKB_KEY_DOWN:XKB_KEY_UP);
    mods();
    wl_display_flush(l_.dpy);
  }

private:
  void done() {zwlr_virtual_pointer_v1_frame(vp_); wl_display_flush(l_.dpy);}
  void axis(uint32_t a,int v,int& rest) {
    if (!v) return;
    rest+=v;
    const int notches=rest/120;
    rest-=notches*120;
    zwlr_virtual_pointer_v1_axis_source(vp_,notches?0:2);    // a wheel; smaller steps: continuous
    if (notches) zwlr_virtual_pointer_v1_axis_discrete(vp_,ms(),a,wl_fixed_from_double(v/8.0),notches);
    else zwlr_virtual_pointer_v1_axis(vp_,ms(),a,wl_fixed_from_double(v/8.0));
  }
  // shift, ctrl, caps lock and the language: the compositor wants to be told
  void mods() {
    zwp_virtual_keyboard_v1_modifiers(vk_,xkb_state_serialize_mods(st_,XKB_STATE_MODS_DEPRESSED),
      xkb_state_serialize_mods(st_,XKB_STATE_MODS_LATCHED),xkb_state_serialize_mods(st_,XKB_STATE_MODS_LOCKED),
      xkb_state_serialize_layout(st_,XKB_STATE_LAYOUT_EFFECTIVE));
  }
  // the student's own keyboard layouts; the system's default if there is no keyboard
  bool keymap() {
    ctx_=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!ctx_) return false;
    static const wl_seat_listener SEAT={[](void* s,wl_seat*,uint32_t c){((wayland_input*)s)->caps_=c;},nullptr};
    wl_seat_add_listener(seat_,&SEAT,this);
    if (wl_display_roundtrip(l_.dpy)<0) return false;
    if (caps_&WL_SEAT_CAPABILITY_KEYBOARD) {
      static const wl_keyboard_listener KB={
        [](void* s,wl_keyboard*,uint32_t f,int32_t fd,uint32_t n){((wayland_input*)s)->got_map(f,fd,n);},
        [](void*,wl_keyboard*,uint32_t,wl_surface*,wl_array*){},[](void*,wl_keyboard*,uint32_t,wl_surface*){},
        [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t){},
        [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t){},nullptr};
      wl_keyboard* k=wl_seat_get_keyboard(seat_);
      wl_keyboard_add_listener(k,&KB,this);
      const int r=wl_display_roundtrip(l_.dpy);
      wl_keyboard_destroy(k);
      if (r<0) return false;
    }
    if (!map_) map_=xkb_keymap_new_from_names(ctx_,nullptr,XKB_KEYMAP_COMPILE_NO_FLAGS);
    st_=map_?xkb_state_new(map_):nullptr;
    return st_!=nullptr;
  }
  void got_map(uint32_t format,int fd,uint32_t n) {
    if (format==WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1&&n>1&&!map_) {
      void* p=mmap(nullptr,n,PROT_READ,MAP_PRIVATE,fd,0);
      if (p!=MAP_FAILED) {
        map_=xkb_keymap_new_from_buffer(ctx_,(const char*)p,strnlen((const char*)p,n),XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
        munmap(p,n);
      }
    }
    close(fd);
  }
  bool send_keymap() {
    char* s=xkb_keymap_get_as_string(map_,XKB_KEYMAP_FORMAT_TEXT_V1);
    if (!s) return false;
    const size_t n=std::strlen(s)+1;
    int fd=memfd_create("computer-inspector-keys",MFD_CLOEXEC);
    const bool ok=fd>=0&&write(fd,s,n)==(ssize_t)n;
    if (ok) {zwp_virtual_keyboard_v1_keymap(vk_,WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,fd,(uint32_t)n); wl_display_flush(l_.dpy);}
    if (fd>=0) close(fd);
    std::free(s);
    return ok;
  }
  // reads what the compositor sent, without waiting; false when the connection is gone
  bool pump() {
    while (wl_display_prepare_read(l_.dpy)!=0) if (wl_display_dispatch_pending(l_.dpy)<0) return false;
    pollfd p{wl_display_get_fd(l_.dpy),POLLIN,0};
    if (poll(&p,1,0)>0&&(p.revents&POLLIN)) {
      if (wl_display_read_events(l_.dpy)<0) return false;
    } else wl_display_cancel_read(l_.dpy);
    return wl_display_dispatch_pending(l_.dpy)>=0&&wl_display_get_error(l_.dpy)==0&&!(p.revents&(POLLERR|POLLHUP));
  }
  wayland_link l_;
  const wayland_link::monitor* mon_=nullptr;
  wl_seat* seat_=nullptr;
  uint32_t caps_=0;
  zwlr_virtual_pointer_v1* vp_=nullptr;
  zwp_virtual_keyboard_v1* vk_=nullptr;
  xkb_context* ctx_=nullptr;
  xkb_keymap* map_=nullptr;
  xkb_state* st_=nullptr;
  int rx_=0,ry_=0;                           // parts of a notch
};
}

std::unique_ptr<input_sink> make_wayland_input() {
  auto i=std::make_unique<wayland_input>();
  if (!i->open()) return nullptr;
  return i;
}
