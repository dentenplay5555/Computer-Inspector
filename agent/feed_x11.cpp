// the screen of an x11 session through shared memory (mit-shm), with the pointer drawn on it
#include "feed.hpp"
#include "x11_monitor.hpp"
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <chrono>
#include <cstring>
#include <mutex>
#include <sys/ipc.h>
#include <sys/shm.h>

void x11_quiet() {XSetErrorHandler([](Display*,XErrorEvent*){return 0;});}

std::vector<screen_info> x11_screens(Display* d) {
  std::vector<screen_info> v;
  int n=0;
  if (XRRMonitorInfo* m=XRRGetMonitors(d,DefaultRootWindow(d),True,&n)) {
    for (int i=0;i<n;i++) {
      char* s=XGetAtomName(d,m[i].name);
      v.push_back({s?s:"monitor-"+std::to_string(i),m[i].x,m[i].y,m[i].width,m[i].height,m[i].primary!=0});
      if (s) XFree(s);
    }
    XRRFreeMonitors(m);
  }
  sort_screens(v);
  return v;
}
x11_area x11_monitor(Display* d) {
  const Window root=DefaultRootWindow(d);
  XWindowAttributes a;
  x11_area r;
  if (!XGetWindowAttributes(d,root,&a)) return r;
  r.w=a.width; r.h=a.height;
  const auto v=x11_screens(d);
  if (const screen_info* p=pick_screen(v)) r={p->x,p->y,p->w,p->h};
  // stay on the desktop
  r.x=std::clamp(r.x,0,a.width-1); r.y=std::clamp(r.y,0,a.height-1);
  r.w=std::min(r.w,a.width-r.x); r.h=std::min(r.h,a.height-r.y);
  return r;
}

namespace {
int64_t now_us() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
class x11_feed: public screen_feed {
public:
  ~x11_feed() override {
    drop();
    if (d_) XCloseDisplay(d_);
  }
  bool open(int fps,canvas& c,crew& k,std::string& why) override {
    gap_=1000000/fps;
    x11_quiet();
    if (!(d_=XOpenDisplay(nullptr))) {why="cannot connect to the x11 session"; return false;}
    if (take(c,k)!=got::fresh) {why="the x11 screen cannot be read"; return false;}
    return true;
  }
  got take(canvas& c,crew& k) override {
    // x11 does not say whether something changed: look once per frame, not more often
    const int64_t t=now_us();
    if (im_&&t-at_<gap_-2000) return got::same;
    if (t-looked_>1000000) {                 // the resolution may have changed
      looked_=t;
      x11_area a=x11_monitor(d_);
      if (!im_||a.x!=a_.x||a.y!=a_.y||a.w!=a_.w||a.h!=a_.h) {
        drop();
        a_=a;
        if (a.w<16||a.h<16||!make_image()) return got::unavailable;
      }
    }
    if (!im_) return got::unavailable;
    at_=t;
    if (!grab()) {looked_=0; drop(); return got::unavailable;}
    const size_t n=(size_t)(a_.w&~1)*4;
    const bool all=c.size(a_.w,a_.h)||clean_.size()!=n*(size_t)c.h;
    if (all) {clean_.assign(n*(size_t)c.h,0); c.touch(0,c.h); ptr_={};}
    int y0=c.h,y1=0;
    std::mutex m;
    k.lines(0,c.h,[&](int a,int b) {
      int lo=c.h,hi=0;
      for (int y=a;y<b;y++) {
        const char* from=im_->data+(size_t)y*im_->bytes_per_line;
        uint8_t* to=&clean_[(size_t)y*n];
        if (!all&&std::memcmp(to,from,n)==0) continue;
        std::memcpy(to,from,n);
        lo=std::min(lo,y); hi=y+1;
      }
      if (lo<hi) {std::lock_guard<std::mutex> g(m); y0=std::min(y0,lo); y1=std::max(y1,hi);}
    });
    return pointer(c,n,y0,y1)?got::fresh:got::same;
  }
  std::string name() const override {return shm_?"x11 shared memory":"x11";}

private:
  struct spot {int x=0,y=0,h=0; unsigned long serial=0; bool on=false;};
  bool make_image() {
    const int s=DefaultScreen(d_);
    Visual* v=DefaultVisual(d_,s);
    const unsigned depth=(unsigned)DefaultDepth(d_,s);
    if (v->red_mask!=0xFF0000||v->blue_mask!=0xFF||(depth!=24&&depth!=32)) return false;
    if (XShmQueryExtension(d_)) {
      im_=XShmCreateImage(d_,v,depth,ZPixmap,nullptr,&info_,(unsigned)a_.w,(unsigned)a_.h);
      if (im_) {
        info_.shmid=shmget(IPC_PRIVATE,(size_t)im_->bytes_per_line*im_->height,IPC_CREAT|0600);
        info_.shmaddr=info_.shmid<0?(char*)-1:(char*)shmat(info_.shmid,nullptr,0);
        if (info_.shmaddr!=(char*)-1) {
          im_->data=info_.shmaddr;
          info_.readOnly=False;
          shm_=XShmAttach(d_,&info_)!=0;
          XSync(d_,False);
          // refused (another computer's display): only the picture itself tells
          shm_=shm_&&XShmGetImage(d_,DefaultRootWindow(d_),im_,a_.x,a_.y,AllPlanes);
          if (!shm_) shmdt(info_.shmaddr);
        }
        if (info_.shmid>=0) shmctl(info_.shmid,IPC_RMID,nullptr);   // gone when both sides let go
        if (!shm_) {im_->data=nullptr; XDestroyImage(im_); im_=nullptr;}
      }
    }
    if (!im_) im_=XGetImage(d_,DefaultRootWindow(d_),a_.x,a_.y,(unsigned)a_.w,(unsigned)a_.h,AllPlanes,ZPixmap);
    if (im_&&im_->bits_per_pixel!=32) drop();
    return im_!=nullptr;
  }
  void drop() {
    if (!im_) return;
    if (shm_) {
      XShmDetach(d_,&info_);
      XSync(d_,False);
      im_->data=nullptr;
      XDestroyImage(im_);
      shmdt(info_.shmaddr);
    } else XDestroyImage(im_);
    im_=nullptr; shm_=false;
  }
  bool grab() {
    if (shm_) return XShmGetImage(d_,DefaultRootWindow(d_),im_,a_.x,a_.y,AllPlanes)!=0;
    return XGetSubImage(d_,DefaultRootWindow(d_),a_.x,a_.y,(unsigned)a_.w,(unsigned)a_.h,AllPlanes,ZPixmap,im_,0,0)!=nullptr;
  }
  // copies the changed lines y0..y1-1 to the canvas with the pointer on them. false: nothing changed
  bool pointer(canvas& c,size_t n,int y0,int y1) {
    XFixesCursorImage* p=XFixesGetCursorImage(d_);
    spot s;
    if (p) {s.x=p->x-p->xhot-a_.x; s.y=p->y-p->yhot-a_.y; s.h=p->height; s.serial=p->cursor_serial; s.on=true;}
    const bool moved=s.on!=ptr_.on||s.x!=ptr_.x||s.y!=ptr_.y||s.serial!=ptr_.serial;
    if (moved||y0<y1) {
      for (const spot& q:{ptr_,s}) if (q.on) {   // the lines it was on, and is on now
        const int a=std::clamp(q.y,0,c.h),b=std::clamp(q.y+q.h,0,c.h);
        if (a<b) {y0=std::min(y0,a); y1=std::max(y1,b);}
      }
    }
    ptr_=s;
    if (y0<y1) {
      std::memcpy(&c.px[(size_t)y0*n],&clean_[(size_t)y0*n],(size_t)(y1-y0)*n);
      c.touch(y0,y1);
      if (p) draw(c,*p,s);
    }
    if (p) XFree(p);
    return y0<y1;
  }
  static void draw(canvas& c,const XFixesCursorImage& p,const spot& s) {
    for (int y=std::max(0,-s.y);y<p.height&&s.y+y<c.h;y++)
      for (int x=std::max(0,-s.x);x<p.width&&s.x+x<c.w;x++) {
        const uint32_t v=(uint32_t)p.pixels[(size_t)y*p.width+x];      // argb, already multiplied by alpha
        const uint32_t a=v>>24;
        if (!a) continue;
        uint8_t* o=&c.px[((size_t)(s.y+y)*c.w+(size_t)(s.x+x))*4];
        for (int i=0;i<3;i++) o[i]=(uint8_t)std::min(255u,((v>>(8*i))&255)+o[i]*(255-a)/255);
      }
  }

  Display* d_=nullptr;
  XImage* im_=nullptr;
  XShmSegmentInfo info_{};
  bool shm_=false;
  x11_area a_;
  int64_t gap_=16000,at_=0,looked_=0;
  std::vector<uint8_t> clean_;               // the desktop without the pointer
  spot ptr_;
};
}

std::unique_ptr<screen_feed> make_x11_feed() {
  x11_quiet();
  Display* d=XOpenDisplay(nullptr);
  if (!d) return nullptr;
  int e,r;
  const bool ok=XFixesQueryExtension(d,&e,&r)&&XRRQueryExtension(d,&e,&r);
  XCloseDisplay(d);
  if (!ok) return nullptr;
  return std::make_unique<x11_feed>();
}
