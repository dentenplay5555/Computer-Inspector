// the cover on linux (agent --lock-window, see lock_posix.cpp).
// wayland: ext-session-lock, the same protocol real screen lockers use, so the compositor
// itself gives the mouse and keyboard to nobody else. hyprland, sway and others have it,
// gnome and kde do not. x11: one window over everything that holds the mouse and keyboard.
// in both the cover is all that can be seen of the screen, for the teacher too
#include "lock.hpp"
#include "screen_wayland.hpp"
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <map>
#include <poll.h>
#include <string>
#include <unistd.h>
#include <vector>
#ifdef HAVE_PANGO
#include <pango/pangocairo.h>
#endif

namespace {
std::string words;
volatile std::sig_atomic_t ended=0;
bool told=false;
void answer(const std::string& a) {
  if (told) return;
  told=true;
  (void)!write(1,(a+"\n").data(),a.size()+1);
}
// the agent closed its end, or is gone
bool agent_gone(short ev) {
  if (!(ev&(POLLIN|POLLHUP|POLLERR))) return false;
  char b[256];
  const ssize_t n=read(0,b,sizeof b);        // "teacher ...": nothing to do here
  return n==0||(n<0&&errno!=EINTR&&errno!=EAGAIN);
}
}

#ifdef HAVE_WAYLAND_FEED
#include "wayland_link.hpp"
#include "ext-session-lock-v1-client-protocol.h"
#include <sys/mman.h>

namespace {
class way_lock {
public:
  int run() {
    if (!l_.open()) {answer("no the wayland session does not answer"); return 1;}
    mgr_=(ext_session_lock_manager_v1*)l_.bind(&ext_session_lock_manager_v1_interface,1);
    comp_=(wl_compositor*)l_.bind(&wl_compositor_interface,4);
    shm_=(wl_shm*)l_.bind(&wl_shm_interface,1);
    if (!mgr_) {answer("no this desktop does not let programs lock it (hyprland and sway do, gnome and kde do not)"); return 1;}
    if (!comp_||!shm_) {answer("no the wayland session is missing something"); return 1;}
    if (auto* s=(wl_seat*)l_.bind(&wl_seat_interface,1)) {
      static const wl_seat_listener SEAT={[](void* me,wl_seat* s,uint32_t caps) {
        auto* p=(way_lock*)me;
        if (!(caps&WL_SEAT_CAPABILITY_POINTER)||p->ptr_) return;
        p->ptr_=wl_seat_get_pointer(s);
        wl_pointer_add_listener(p->ptr_,&POINTER,p);
      },nullptr};
      wl_seat_add_listener(s,&SEAT,this);
    }
    begin();
    while (!ended) {
      while (wl_display_prepare_read(l_.dpy)!=0) if (wl_display_dispatch_pending(l_.dpy)<0) return 1;
      if (wl_display_flush(l_.dpy)<0&&errno!=EAGAIN) {wl_display_cancel_read(l_.dpy); return 1;}
      pollfd f[2]={{wl_display_get_fd(l_.dpy),POLLIN,0},{0,POLLIN,0}};
      const int n=poll(f,2,1000);
      if (n>0&&(f[0].revents&(POLLIN|POLLHUP|POLLERR))) {if (wl_display_read_events(l_.dpy)<0) return 1;}   // the session ended
      else wl_display_cancel_read(l_.dpy);
      if (wl_display_dispatch_pending(l_.dpy)<0) return 1;
      if (n>0&&agent_gone(f[1].revents)) break;
      if (over_) {                           // another screen locker has it: take over when it is done
        drop();
        answer("ok");                        // locked already, just not by this
        retry_=true;
        continue;
      }
      if (retry_&&n==0) begin();             // once a second
      if (lock_&&!over_) cover();            // a monitor was plugged in
    }
    // still asking: wait for the answer, as it decides which of the two is allowed
    for (int i=0;lock_&&!locked_&&!over_&&i<40;i++) {
      if (wl_display_roundtrip(l_.dpy)<0) return 1;
      usleep(50000);
    }
    if (locked_) ext_session_lock_v1_unlock_and_destroy(lock_);
    else if (lock_) ext_session_lock_v1_destroy(lock_);
    lock_=nullptr;
    wl_display_roundtrip(l_.dpy);            // or the compositor would think the locker had crashed
    return 0;
  }

private:
  struct surf {way_lock* me; const wayland_link::monitor* m; wl_surface* s; ext_session_lock_surface_v1* k; wl_buffer* b;};
  static const wl_pointer_listener POINTER;
  void begin() {
    static const ext_session_lock_v1_listener LOCK={
      [](void* me,ext_session_lock_v1*) {((way_lock*)me)->locked_=true; answer("ok");},
      [](void* me,ext_session_lock_v1*) {((way_lock*)me)->over_=true;}};
    retry_=over_=locked_=false;
    lock_=ext_session_lock_manager_v1_lock(mgr_);
    ext_session_lock_v1_add_listener(lock_,&LOCK,this);
    // refused ("finished") comes at once, and the compositor then knows no covers of this lock
    if (wl_display_roundtrip(l_.dpy)>=0&&!over_) cover();
  }
  void drop() {
    for (auto& [id,s]:on_) {
      ext_session_lock_surface_v1_destroy(s.k);
      wl_surface_destroy(s.s);
      if (s.b) wl_buffer_destroy(s.b);
    }
    on_.clear();
    if (lock_) {if (locked_) ext_session_lock_v1_unlock_and_destroy(lock_); else ext_session_lock_v1_destroy(lock_);}
    lock_=nullptr;
    over_=locked_=false;
  }
  void cover() {
    static const ext_session_lock_surface_v1_listener SURF={
      [](void* s,ext_session_lock_surface_v1* k,uint32_t serial,uint32_t w,uint32_t h) {
        ext_session_lock_surface_v1_ack_configure(k,serial);
        ((surf*)s)->me->paint(*(surf*)s,(int)w,(int)h);
      }};
    for (const auto& m:l_.monitors()) {
      auto it=on_.find(m->id);
      if (m->gone) {
        if (it==on_.end()) continue;
        ext_session_lock_surface_v1_destroy(it->second.k);
        wl_surface_destroy(it->second.s);
        if (it->second.b) wl_buffer_destroy(it->second.b);
        on_.erase(it);
      } else if (it==on_.end()) {
        surf& s=on_[m->id];
        s={this,m.get(),wl_compositor_create_surface(comp_),nullptr,nullptr};
        s.k=ext_session_lock_v1_get_lock_surface(lock_,s.s,m->out);
        ext_session_lock_surface_v1_add_listener(s.k,&SURF,&s);
      }
    }
  }
  void paint(surf& s,int w,int h) {
    if (w<1||h<1||w>16384||h>16384) return;
    // w and h are after the zoom level: twice as many pixels where the monitor has more
    const int z=std::max(s.m->w,s.m->h)>std::max(w,h)&&wl_surface_get_version(s.s)>=3?2:1;
    const int W=w*z,H=h*z;
    const size_t n=(size_t)W*H*4;
    const int fd=memfd_create("ci-lock",MFD_CLOEXEC);
    if (fd<0||ftruncate(fd,(off_t)n)!=0) {if (fd>=0) close(fd); return;}
    void* p=mmap(nullptr,n,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if (p==MAP_FAILED) {close(fd); return;}
    lock_draw((uint32_t*)p,W,H,W,words);
    munmap(p,n);
    wl_shm_pool* pool=wl_shm_create_pool(shm_,fd,(int)n);
    wl_buffer* b=wl_shm_pool_create_buffer(pool,0,W,H,W*4,WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    if (z>1) wl_surface_set_buffer_scale(s.s,z);
    wl_surface_attach(s.s,b,0,0);
    wl_surface_damage(s.s,0,0,w,h);
    wl_surface_commit(s.s);
    if (s.b) wl_buffer_destroy(s.b);
    s.b=b;
  }
  wayland_link l_;
  ext_session_lock_manager_v1* mgr_=nullptr;
  wl_compositor* comp_=nullptr;
  wl_shm* shm_=nullptr;
  wl_pointer* ptr_=nullptr;
  ext_session_lock_v1* lock_=nullptr;
  bool locked_=false,over_=false,retry_=false;
  std::map<uint32_t,surf> on_;               // monitor -> its cover
};
// no pointer on the cover
const wl_pointer_listener way_lock::POINTER=[]{
  wl_pointer_listener l{};
  l.enter=[](void*,wl_pointer* p,uint32_t serial,wl_surface*,wl_fixed_t,wl_fixed_t) {wl_pointer_set_cursor(p,serial,nullptr,0,0);};
  l.leave=[](void*,wl_pointer*,uint32_t,wl_surface*) {};
  l.motion=[](void*,wl_pointer*,uint32_t,wl_fixed_t,wl_fixed_t) {};
  l.button=[](void*,wl_pointer*,uint32_t,uint32_t,uint32_t,uint32_t) {};
  l.axis=[](void*,wl_pointer*,uint32_t,uint32_t,wl_fixed_t) {};
  return l;
}();
}
#endif

#ifdef HAVE_X11_FEED
#include "x11_monitor.hpp"
#include <X11/Xutil.h>

namespace {
int x11_lock() {
  x11_quiet();
  Display* d=XOpenDisplay(nullptr);
  if (!d) {answer("no cannot connect to the x11 session"); return 1;}
  const int s=DefaultScreen(d);
  const Window root=RootWindow(d,s);
  Visual* v=DefaultVisual(d,s);
  const int depth=DefaultDepth(d,s);
  if (v->red_mask!=0xFF0000||v->blue_mask!=0xFF||(depth!=24&&depth!=32)) {answer("no this x11 screen has unusual colors"); return 1;}
  XSetWindowAttributes a{};
  a.override_redirect=True;                  // the window manager has no say in it
  a.event_mask=ExposureMask|VisibilityChangeMask;
  Pixmap none=XCreatePixmap(d,root,1,1,1);
  XColor black{};
  a.cursor=XCreatePixmapCursor(d,none,none,&black,&black,0,0);
  int W=DisplayWidth(d,s),H=DisplayHeight(d,s);
  Window w=XCreateWindow(d,root,0,0,(unsigned)W,(unsigned)H,0,CopyFromParent,InputOutput,CopyFromParent,
    CWOverrideRedirect|CWEventMask|CWCursor,&a);
  XSelectInput(d,root,StructureNotifyMask);  // the desktop changed its size
  std::vector<uint32_t> px;
  auto draw=[&]{
    px.assign((size_t)W*H,0);
    for (const auto& m:x11_screens(d))
      if (m.x>=0&&m.y>=0&&m.w>0&&m.h>0&&m.x+m.w<=W&&m.y+m.h<=H) lock_draw(&px[(size_t)m.y*W+m.x],m.w,m.h,W,words);
  };
  draw();
  XMapRaised(d,w);
  // an open menu holds the mouse or keyboard: try for a while
  bool k=false,p=false;
  for (int i=0;i<50&&!ended&&!(k&&p);i++) {
    if (!k) k=XGrabKeyboard(d,w,False,GrabModeAsync,GrabModeAsync,CurrentTime)==GrabSuccess;
    if (!p) p=XGrabPointer(d,w,False,ButtonPressMask,GrabModeAsync,GrabModeAsync,w,a.cursor,CurrentTime)==GrabSuccess;
    if (!(k&&p)) usleep(50000);
  }
  if (!k||!p) {answer("no another program holds the mouse or keyboard"); XCloseDisplay(d); return 1;}
  answer("ok");
  GC gc=XCreateGC(d,w,0,nullptr);
  while (!ended) {
    bool paint=false;
    while (XPending(d)) {
      XEvent e;
      XNextEvent(d,&e);
      if (e.type==Expose) paint=paint||e.xexpose.count==0;
      else if (e.type==VisibilityNotify&&e.xvisibility.state!=VisibilityUnobscured) XRaiseWindow(d,w);
      else if (e.type==ConfigureNotify&&e.xconfigure.window==root&&(e.xconfigure.width!=W||e.xconfigure.height!=H)) {
        W=e.xconfigure.width; H=e.xconfigure.height;
        XResizeWindow(d,w,(unsigned)W,(unsigned)H);
        draw();
        paint=true;
      }
    }
    if (paint)
      if (XImage* im=XCreateImage(d,v,(unsigned)depth,ZPixmap,0,(char*)px.data(),(unsigned)W,(unsigned)H,32,0)) {
        XPutImage(d,w,gc,im,0,0,0,0,(unsigned)W,(unsigned)H);
        im->data=nullptr;                    // belongs to px
        XDestroyImage(im);
      }
    XFlush(d);
    pollfd f[2]={{ConnectionNumber(d),POLLIN,0},{0,POLLIN,0}};
    const int n=poll(f,2,1000);
    if (n>0&&agent_gone(f[1].revents)) break;
  }
  XCloseDisplay(d);                          // takes the window and the grabs with it
  return 0;
}
}
#endif

#ifdef HAVE_PANGO
bool lock_has_text() {return true;}
bool lock_text(const std::string& text,int w,int h,int size,uint8_t* a) {
  cairo_surface_t* s=cairo_image_surface_create(CAIRO_FORMAT_A8,w,h);
  cairo_t* c=cairo_create(s);
  PangoLayout* l=pango_cairo_create_layout(c);
  PangoFontDescription* f=pango_font_description_from_string("Sans");
  pango_font_description_set_absolute_size(f,(double)size*PANGO_SCALE);
  pango_layout_set_font_description(l,f);
  pango_font_description_free(f);
  pango_layout_set_width(l,w*PANGO_SCALE);
  pango_layout_set_wrap(l,PANGO_WRAP_WORD_CHAR);
  pango_layout_set_alignment(l,PANGO_ALIGN_CENTER);
  pango_layout_set_text(l,text.data(),(int)text.size());
  int need=0;
  pango_layout_get_pixel_size(l,nullptr,&need);
  cairo_set_source_rgba(c,1,1,1,1);
  pango_cairo_show_layout(c,l);
  g_object_unref(l);
  cairo_destroy(c);
  cairo_surface_flush(s);
  if (const uint8_t* from=cairo_image_surface_get_data(s))
    for (int y=0;y<h;y++) std::memcpy(a+(size_t)y*w,from+(size_t)y*cairo_image_surface_get_stride(s),(size_t)w);
  cairo_surface_destroy(s);
  return need<=h;
}
#else
bool lock_has_text() {return false;}
bool lock_text(const std::string&,int,int,int,uint8_t*) {return true;}
#endif

int lock_main(const std::string& text) {
  words=text;
  // ending it politely still unlocks properly
  for (int s:{SIGTERM,SIGINT,SIGHUP}) std::signal(s,[](int){ended=1;});
  std::signal(SIGPIPE,SIG_IGN);
  if (on_wayland()) {
#ifdef HAVE_WAYLAND_FEED
    static way_lock w;
    return w.run();
#endif
  } else {
#ifdef HAVE_X11_FEED
    return x11_lock();
#endif
  }
  answer("no this agent was built without the libraries for it (README, \"Full-resolution view\")");
  return 1;
}
