// the screen of a wayland session through wlr-screencopy (hyprland, sway and others; gnome and
// kde do not have it). the compositor answers only when something changed, so a still screen
// costs nothing. a thread of its own waits for it
#include "feed.hpp"
#include "wayland_link.hpp"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

namespace {
constexpr uint32_t cc(char a,char b,char c,char d) {return (uint32_t)a|(uint32_t)b<<8|(uint32_t)c<<16|(uint32_t)d<<24;}
enum class order {none,bgrx,rgbx,bgr30,rgb30};      // in memory; bgr30: blue in the low bits
order order_of(uint32_t f) {
  switch (f) {
    case WL_SHM_FORMAT_ARGB8888: case WL_SHM_FORMAT_XRGB8888: return order::bgrx;
    case cc('X','B','2','4'): case cc('A','B','2','4'): return order::rgbx;
    case cc('X','R','3','0'): case cc('A','R','3','0'): return order::bgr30;
    case cc('X','B','3','0'): case cc('A','B','3','0'): return order::rgb30;
  }
  return order::none;
}
// one line to bgrx
void to_bgrx(order o,const uint8_t* from,uint8_t* to,int w) {
  for (int x=0;x<w;x++,from+=4,to+=4) {
    uint32_t v;
    std::memcpy(&v,from,4);
    uint8_t lo=o==order::rgbx?(uint8_t)v:(uint8_t)(v>>2);
    uint8_t mid=o==order::rgbx?(uint8_t)(v>>8):(uint8_t)(v>>12);
    uint8_t hi=o==order::rgbx?(uint8_t)(v>>16):(uint8_t)(v>>22);
    const bool swap=o!=order::bgr30;
    to[0]=swap?hi:lo; to[1]=mid; to[2]=swap?lo:hi; to[3]=255;
  }
}

class wayland_feed: public screen_feed {
public:
  wayland_feed(): wake_(eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK)) {}
  ~wayland_feed() override {
    {std::lock_guard<std::mutex> l(mu_); end_=true;}
    uint64_t one=1;
    if (write(wake_,&one,sizeof one)<0) {}
    cv_.notify_all();
    if (th_.joinable()) th_.join();
    drop_buffer();
    close(wake_);
  }
  bool open(int,canvas& c,crew& k,std::string& why) override {
    th_=std::thread([this]{run();});
    {
      std::unique_lock<std::mutex> l(mu_);
      cv_.wait_for(l,std::chrono::seconds(3),[&]{return full_||!why_.empty();});
      if (!full_) {why=why_.empty()?"the compositor gave no picture":why_; return false;}
    }
    return take(c,k)==got::fresh;
  }
  got take(canvas& c,crew& k) override {
    std::unique_lock<std::mutex> l(mu_);
    if (!full_) return broken_?got::unavailable:got::same;
    const bool all=c.size(w_,h_);
    std::mutex m;
    k.lines(0,c.h,[&](int a,int b) {
      std::vector<uint8_t> tmp(ord_==order::bgrx?0:(size_t)c.w*4);
      const size_t n=(size_t)c.w*4;
      int lo=c.h,hi=0;
      for (int y=a;y<b;y++) {
        const uint8_t* from=mem_+(size_t)(flip_?h_-1-y:y)*stride_;
        if (ord_!=order::bgrx) {to_bgrx(ord_,from,tmp.data(),c.w); from=tmp.data();}
        uint8_t* to=&c.px[(size_t)y*n];
        if (!all&&std::memcmp(to,from,n)==0) continue;
        std::memcpy(to,from,n);
        lo=std::min(lo,y); hi=y+1;
      }
      if (lo<hi) {std::lock_guard<std::mutex> g(m); c.touch(lo,hi);}
    });
    full_=false;
    l.unlock();
    cv_.notify_all();                        // the thread asks for the next one
    return got::fresh;
  }
  std::string name() const override {return "wayland screencopy";}

private:
  struct frame {
    uint32_t fmt=0,w=0,h=0,stride=0,flags=0;
    bool buf=false,listed=false,ready=false,failed=false;
  };
  static frame* F(void* p) {return (frame*)p;}
  void fail(const std::string& why) {
    {std::lock_guard<std::mutex> l(mu_); broken_=true; why_=why;}
    cv_.notify_all();
  }
  void run() {
    while (!end_) {
      once();
      std::unique_lock<std::mutex> l(mu_);
      if (broken_) cv_.wait_for(l,std::chrono::milliseconds(300),[&]{return end_.load();});
    }
  }
  // waits for the compositor, or for the end
  bool pump(wl_display* d) {
    while (wl_display_prepare_read(d)!=0) if (wl_display_dispatch_pending(d)<0) return false;
    while (wl_display_flush(d)<0) {
      if (errno!=EAGAIN) {wl_display_cancel_read(d); return false;}
      pollfd o{wl_display_get_fd(d),POLLOUT,0};
      poll(&o,1,100);
    }
    pollfd p[2]={{wl_display_get_fd(d),POLLIN,0},{wake_,POLLIN,0}};
    if (poll(p,2,-1)<=0||!(p[0].revents&POLLIN)) {
      wl_display_cancel_read(d);
      return !end_&&!(p[0].revents&(POLLERR|POLLHUP));
    }
    return wl_display_read_events(d)>=0&&wl_display_dispatch_pending(d)>=0;
  }
  void drop_buffer() {
    if (mem_) munmap(mem_,size_);
    mem_=nullptr; size_=0;
  }
  wl_buffer* make_buffer(wl_shm* shm,const frame& f) {
    std::lock_guard<std::mutex> l(mu_);
    drop_buffer();
    if (f.w<16||f.h<16||f.w>16384||f.h>16384||f.stride<f.w*4) return nullptr;
    const size_t n=(size_t)f.stride*f.h;
    int fd=memfd_create("computer-inspector",MFD_CLOEXEC);
    if (fd<0) return nullptr;
    void* p=ftruncate(fd,(off_t)n)==0?mmap(nullptr,n,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0):MAP_FAILED;
    if (p==MAP_FAILED) {close(fd); return nullptr;}
    mem_=(uint8_t*)p; size_=n; w_=(int)f.w; h_=(int)f.h; stride_=f.stride;
    wl_shm_pool* pool=wl_shm_create_pool(shm,fd,(int32_t)n);
    wl_buffer* b=wl_shm_pool_create_buffer(pool,0,(int32_t)f.w,(int32_t)f.h,(int32_t)f.stride,f.fmt);
    wl_shm_pool_destroy(pool);
    close(fd);
    return b;
  }
  // one connection: pictures until something goes wrong (a monitor that went away, say)
  void once() {
    static const zwlr_screencopy_frame_v1_listener EV={
      [](void* p,zwlr_screencopy_frame_v1*,uint32_t f,uint32_t w,uint32_t h,uint32_t s) {
        // several may be offered: take one that can be read here
        if (F(p)->buf&&order_of(F(p)->fmt)!=order::none) return;
        F(p)->fmt=f; F(p)->w=w; F(p)->h=h; F(p)->stride=s; F(p)->buf=true;
      },
      [](void* p,zwlr_screencopy_frame_v1*,uint32_t f) {F(p)->flags=f;},
      [](void* p,zwlr_screencopy_frame_v1*,uint32_t,uint32_t,uint32_t) {F(p)->ready=true;},
      [](void* p,zwlr_screencopy_frame_v1*) {F(p)->failed=true;},
      [](void*,zwlr_screencopy_frame_v1*,uint32_t,uint32_t,uint32_t,uint32_t) {},
      [](void*,zwlr_screencopy_frame_v1*,uint32_t,uint32_t,uint32_t) {},
      [](void* p,zwlr_screencopy_frame_v1*) {F(p)->listed=true;}};
    wayland_link l;
    if (!l.open()) return fail("cannot connect to the wayland session");
    auto* mgr=(zwlr_screencopy_manager_v1*)l.bind(&zwlr_screencopy_manager_v1_interface,3);
    auto* shm=(wl_shm*)l.bind(&wl_shm_interface,1);
    const auto* out=l.pick();
    if (!mgr||!shm) return fail("this compositor has no wlr-screencopy");
    if (!out) return fail(wanted_monitor().empty()?"no monitor":"no monitor named "+wanted_monitor());
    const int mw=out->w,mh=out->h;
    const uint32_t ver=zwlr_screencopy_manager_v1_get_version(mgr);
    wl_buffer* buf=nullptr;
    frame have;                              // what buf was made for
    bool first=true;
    while (!end_) {
      frame f;
      auto* fr=zwlr_screencopy_manager_v1_capture_output(mgr,1,out->out);
      zwlr_screencopy_frame_v1_add_listener(fr,&EV,&f);
      bool asked=false;
      while (!f.ready&&!f.failed) {
        if (!asked&&f.buf&&(f.listed||ver<3)) {
          if (order_of(f.fmt)==order::none) return fail("unknown pixel format "+std::to_string(f.fmt));
          if (!buf||f.w!=have.w||f.h!=have.h||f.stride!=have.stride||f.fmt!=have.fmt) {
            if (buf) wl_buffer_destroy(buf);
            if (!(buf=make_buffer(shm,f))) return fail("no memory for the picture");
            have=f;
          }
          // the first one at once, then each time something changed
          if (first||ver<2) zwlr_screencopy_frame_v1_copy(fr,buf);
          else zwlr_screencopy_frame_v1_copy_with_damage(fr,buf);
          asked=true;
        }
        if (!pump(l.dpy)) return fail("the wayland session ended");
        if (out->gone) return fail("the monitor was switched off");
        // another resolution: some compositors never answer the old request
        if (out->w!=mw||out->h!=mh) return;
      }
      zwlr_screencopy_frame_v1_destroy(fr);
      if (f.failed) return fail("the compositor refused the picture");
      first=false;
      std::unique_lock<std::mutex> g(mu_);
      ord_=order_of(f.fmt); flip_=(f.flags&1)!=0;
      full_=true; broken_=false; why_.clear();
      cv_.notify_all();
      cv_.wait(g,[&]{return !full_||end_;});
    }
  }

  std::thread th_;
  std::atomic<bool> end_{false};
  int wake_;
  std::mutex mu_;                            // guards everything below
  std::condition_variable cv_;
  bool full_=false,broken_=false,flip_=false;   // full_: the buffer has a picture not taken yet
  std::string why_;
  order ord_=order::bgrx;
  uint8_t* mem_=nullptr;
  size_t size_=0,stride_=0;
  int w_=0,h_=0;
};
}

std::unique_ptr<screen_feed> make_wayland_feed() {
  wayland_link l;
  if (!l.open()||!l.version("zwlr_screencopy_manager_v1")) return nullptr;
  return std::make_unique<wayland_feed>();
}
