// the drawing window on linux (agent --draw-window, see draw_posix.cpp). wayland: a surface on
// the overlay layer (wlr-layer-shell: hyprland, sway, kde and others; gnome does not have it).
// x11: a window with the shape of the lines, so it needs no compositor. both let the mouse through
#include "draw.hpp"
#include "screen_wayland.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace {
void answer(const std::string& a) {(void)!write(1,(a+"\n").data(),a.size()+1);}
[[maybe_unused]] int64_t now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// the agent's lines. todo: the most sketch::feed asked for since the last paint
struct lines {
  sketch sk;
  std::string rest;
  int todo=0;
  // false: the agent closed it, or is gone
  bool read_some() {
    char b[8192];
    for (;;) {
      const ssize_t n=read(0,b,sizeof b);
      if (n<0) return errno==EINTR||errno==EAGAIN;
      if (n==0) return false;
      for (ssize_t i=0;i<n;i++) {
        if (b[i]!='\n') {if (rest.size()<65536) rest+=b[i]; continue;}
        todo=std::max(todo,sk.feed(rest));
        rest.clear();
      }
    }
  }
  void paint(std::vector<uint32_t>& px,int w,int h) {
    if (todo==2) sk.paint_all(px.data(),w,h,w); else if (todo==1) sk.paint_new(px.data(),w,h,w);
    todo=0;
  }
};
}

#ifdef HAVE_WAYLAND_FEED
#include "wayland_link.hpp"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include <sys/mman.h>

namespace {
class way_draw {
public:
  int run(const screen_info& want) {
    if (!l_.open()) {answer("no the wayland session does not answer"); return 1;}
    comp_=(wl_compositor*)l_.bind(&wl_compositor_interface,4);
    shm_=(wl_shm*)l_.bind(&wl_shm_interface,1);
    auto* shell=(zwlr_layer_shell_v1*)l_.bind(&zwlr_layer_shell_v1_interface,3);
    if (!shell) {answer("no this desktop does not let programs draw over it (hyprland, sway and kde do, gnome does not)"); return 1;}
    if (!comp_||!shm_) {answer("no the wayland session is missing something"); return 1;}
    for (const auto& m:l_.monitors()) if (!m->gone&&m->x==want.x&&m->y==want.y&&m->w==want.w&&m->h==want.h) mon_=m.get();
    if (!mon_) {answer("no that monitor is gone"); return 1;}
    surf_=wl_compositor_create_surface(comp_);
    wl_region* none=wl_compositor_create_region(comp_);
    wl_surface_set_input_region(surf_,none); // the mouse goes through all of it
    wl_region_destroy(none);
    static const zwlr_layer_surface_v1_listener ON={
      [](void* me,zwlr_layer_surface_v1* s,uint32_t serial,uint32_t w,uint32_t h) {
        zwlr_layer_surface_v1_ack_configure(s,serial);
        ((way_draw*)me)->size((int)w,(int)h);
      },
      [](void* me,zwlr_layer_surface_v1*) {((way_draw*)me)->closed_=true;}};
    auto* ls=zwlr_layer_shell_v1_get_layer_surface(shell,surf_,mon_->out,ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,"computer-inspector-draw");
    zwlr_layer_surface_v1_add_listener(ls,&ON,this);
    zwlr_layer_surface_v1_set_anchor(ls,15); // all four sides
    zwlr_layer_surface_v1_set_exclusive_zone(ls,-1);   // over bars too
    wl_surface_commit(surf_);
    for (int i=0;i<20&&!W_&&!closed_;i++) if (wl_display_roundtrip(l_.dpy)<0) break;
    if (!W_||closed_) {answer("no the desktop did not show the window"); return 1;}
    answer("ok");
    int64_t at=0;
    while (!closed_&&!mon_->gone) {
      const int64_t t=now_ms();
      if (in_.todo&&t-at>=16&&show()) at=t;
      while (wl_display_prepare_read(l_.dpy)!=0) if (wl_display_dispatch_pending(l_.dpy)<0) return 1;
      if (wl_display_flush(l_.dpy)<0&&errno!=EAGAIN) {wl_display_cancel_read(l_.dpy); return 1;}
      pollfd f[2]={{wl_display_get_fd(l_.dpy),POLLIN,0},{0,POLLIN,0}};
      const int n=poll(f,2,in_.todo?16:1000);
      if (n>0&&f[0].revents) {if (wl_display_read_events(l_.dpy)<0) return 1;}
      else wl_display_cancel_read(l_.dpy);
      if (wl_display_dispatch_pending(l_.dpy)<0) return 1;
      if (n>0&&f[1].revents&&!in_.read_some()) return 0;
    }
    return 0;
  }

private:
  struct buf {wl_buffer* b=nullptr; uint32_t* p=nullptr; size_t n=0; bool busy=false;};
  void drop(buf& b) {
    if (b.b) wl_buffer_destroy(b.b);
    if (b.p) munmap(b.p,b.n);
    b=buf{};
  }
  void size(int w,int h) {
    if (w<1||h<1||w>16384||h>16384) return;
    // w and h are after the zoom level: twice as many pixels where the monitor has more
    z_=std::max(mon_->w,mon_->h)>std::max(w,h)?2:1;
    w_=w; h_=h;
    if (W_!=w*z_||H_!=h*z_) {
      W_=w*z_; H_=h*z_;
      px_.assign((size_t)W_*H_,0);
      for (auto& b:bufs_) {
        drop(b);
        b.n=(size_t)W_*H_*4;
        const int fd=memfd_create("ci-draw",MFD_CLOEXEC);
        if (fd<0) continue;
        void* p=ftruncate(fd,(off_t)b.n)==0?mmap(nullptr,b.n,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0):MAP_FAILED;
        if (p!=MAP_FAILED) {
          b.p=(uint32_t*)p;
          wl_shm_pool* pool=wl_shm_create_pool(shm_,fd,(int)b.n);
          b.b=wl_shm_pool_create_buffer(pool,0,W_,H_,W_*4,WL_SHM_FORMAT_ARGB8888);
          wl_shm_pool_destroy(pool);
          static const wl_buffer_listener FREE={[](void* x,wl_buffer*) {((buf*)x)->busy=false;}};
          wl_buffer_add_listener(b.b,&FREE,&b);
        }
        close(fd);
      }
    }
    in_.todo=2;
    show();
  }
  // false: the compositor still reads both pictures
  bool show() {
    buf* b=nullptr;
    for (auto& x:bufs_) if (x.b&&!x.busy) b=&x;
    if (!b) return false;
    in_.paint(px_,W_,H_);
    std::memcpy(b->p,px_.data(),b->n);
    b->busy=true;
    wl_surface_set_buffer_scale(surf_,z_);
    wl_surface_attach(surf_,b->b,0,0);
    wl_surface_damage(surf_,0,0,w_,h_);
    wl_surface_commit(surf_);
    return true;
  }
  wayland_link l_;
  wl_compositor* comp_=nullptr;
  wl_shm* shm_=nullptr;
  wl_surface* surf_=nullptr;
  const wayland_link::monitor* mon_=nullptr;
  lines in_;
  std::vector<uint32_t> px_;
  buf bufs_[2];
  int w_=0,h_=0,W_=0,H_=0,z_=1;
  bool closed_=false;
};
}
#endif

#ifdef HAVE_X11_FEED
#include "x11_monitor.hpp"
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>

namespace {
int x11_draw(const screen_info& s) {
  x11_quiet();
  Display* d=XOpenDisplay(nullptr);
  if (!d) {answer("no cannot connect to the x11 session"); return 1;}
  const int sc=DefaultScreen(d),depth=DefaultDepth(d,sc);
  Visual* v=DefaultVisual(d,sc);
  int e0=0,e1=0;
  if (!XShapeQueryExtension(d,&e0,&e1)) {answer("no this x11 screen has no shaped windows"); return 1;}
  if (v->red_mask!=0xFF0000||v->blue_mask!=0xFF||(depth!=24&&depth!=32)) {answer("no this x11 screen has unusual colors"); return 1;}
  if (s.w<1||s.h<1||s.w>16384||s.h>16384) {answer("no that monitor is gone"); return 1;}
  const int W=s.w,H=s.h;
  XSetWindowAttributes a{};
  a.override_redirect=True;                  // the window manager has no say in it
  a.event_mask=ExposureMask|VisibilityChangeMask;
  const Window w=XCreateWindow(d,RootWindow(d,sc),s.x,s.y,(unsigned)W,(unsigned)H,0,CopyFromParent,InputOutput,CopyFromParent,
    CWOverrideRedirect|CWEventMask,&a);
  XShapeCombineRectangles(d,w,ShapeBounding,0,0,nullptr,0,ShapeSet,Unsorted);   // nothing drawn, nothing to see
  XShapeCombineRectangles(d,w,ShapeInput,0,0,nullptr,0,ShapeSet,Unsorted);      // the mouse goes through
  XMapRaised(d,w);
  XSync(d,False);
  answer("ok");
  const Pixmap mask=XCreatePixmap(d,w,(unsigned)W,(unsigned)H,1);
  GC gc=XCreateGC(d,w,0,nullptr),mg=XCreateGC(d,mask,0,nullptr);
  XSetForeground(d,mg,1); XSetBackground(d,mg,0);
  const int row=(W+7)/8;
  std::vector<uint32_t> px((size_t)W*H,0),out((size_t)W*H,0);
  std::vector<char> bits((size_t)row*H,0);
  lines in;
  int64_t at=0,raised=0;
  auto put=[&]{
    if (XImage* im=XCreateImage(d,v,(unsigned)depth,ZPixmap,0,(char*)out.data(),(unsigned)W,(unsigned)H,32,0)) {
      XPutImage(d,w,gc,im,0,0,0,0,(unsigned)W,(unsigned)H);
      im->data=nullptr;                      // belongs to out
      XDestroyImage(im);
    }
  };
  for (;;) {
    bool again=false;
    while (XPending(d)) {
      XEvent e;
      XNextEvent(d,&e);
      if (e.type==Expose) again=again||e.xexpose.count==0;
      // not more than twice a second: another window may want to be on top just as much
      else if (e.type==VisibilityNotify&&e.xvisibility.state!=VisibilityUnobscured&&now_ms()-raised>500) {XRaiseWindow(d,w); raised=now_ms();}
    }
    const int64_t t=now_ms();
    if (in.todo&&t-at>=33) {
      in.paint(px,W,H);
      std::fill(bits.begin(),bits.end(),0);
      for (int y=0;y<H;y++)
        for (int x=0;x<W;x++) {
          const uint32_t p=px[(size_t)y*W+x],al=p>>24;
          if (al<128) continue;              // a shape has no half-visible edge
          auto ch=[&](int sh){return std::min(255u,((p>>sh)&255)*255/al);};
          out[(size_t)y*W+x]=0xFF000000|ch(16)<<16|ch(8)<<8|ch(0);
          bits[(size_t)y*row+x/8]|=(char)(1<<(x%8));
        }
      if (XImage* im=XCreateImage(d,v,1,XYBitmap,0,bits.data(),(unsigned)W,(unsigned)H,8,row)) {
        im->bitmap_bit_order=LSBFirst; im->byte_order=LSBFirst;
        XPutImage(d,mask,mg,im,0,0,0,0,(unsigned)W,(unsigned)H);
        im->data=nullptr;                    // belongs to bits
        XDestroyImage(im);
      }
      XShapeCombineMask(d,w,ShapeBounding,0,0,mask,ShapeSet);
      again=true;
      at=t;
    }
    if (again) put();
    XFlush(d);
    pollfd f[2]={{ConnectionNumber(d),POLLIN,0},{0,POLLIN,0}};
    const int n=poll(f,2,in.todo?16:1000);
    if (n>0&&f[1].revents&&!in.read_some()) break;
    if (n>0&&(f[0].revents&(POLLHUP|POLLERR))) break;
  }
  XCloseDisplay(d);
  return 0;
}
}
#endif

bool draw_supported() {
  if (on_wayland()) {
#ifdef HAVE_WAYLAND_FEED
    return true;
#endif
  } else {
#ifdef HAVE_X11_FEED
    return true;
#endif
  }
  return false;
}

int draw_main(const std::vector<std::string>& a) {
  screen_info s;
  if (a.size()==5) {s.id=a[0]; s.x=std::atoi(a[1].c_str()); s.y=std::atoi(a[2].c_str()); s.w=std::atoi(a[3].c_str()); s.h=std::atoi(a[4].c_str());}
  fcntl(0,F_SETFL,O_NONBLOCK);
  if (on_wayland()) {
#ifdef HAVE_WAYLAND_FEED
    static way_draw w;
    return w.run(s);
#endif
  } else {
#ifdef HAVE_X11_FEED
    return x11_draw(s);
#endif
  }
  answer("no this agent was built without the libraries for it (README, \"Full-resolution view\")");
  return 1;
}
