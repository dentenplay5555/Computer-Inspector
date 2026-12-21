// the window with the teacher's screen on linux (show_posix.cpp): an ordinary x11 window. wayland
// desktops show those too (xwayland). libavcodec, which the agent has for the full-resolution
// view, reads the jpeg pictures
#include "show.hpp"
#include "lock.hpp"
#include "../common/show_proto.hpp"
#include <cerrno>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
void tell(char c) {(void)!write(0,&c,1);}
int no(const std::string&why) {
  const std::string s=std::string(1,SHOW_NO)+why;
  (void)!write(0,s.data(),s.size());
  return 1;
}
}

#ifdef HAVE_X11_FEED
#include "x11_monitor.hpp"
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <algorithm>
#include <fcntl.h>
#include <poll.h>
extern "C" {
#include <libavcodec/avcodec.h>
}

namespace {
struct picture {int w=0,h=0; std::vector<uint32_t> px;};
class jpeg {
public:
  jpeg() {
    av_log_set_level(AV_LOG_QUIET);
    const AVCodec* c=avcodec_find_decoder(AV_CODEC_ID_MJPEG);
    c_=c?avcodec_alloc_context3(c):nullptr;
    if (c_) {c_->thread_count=1; c_->max_pixels=(int64_t)shp::MAX_SIDE*shp::MAX_SIDE;}
    if (c_&&avcodec_open2(c_,c,nullptr)<0) avcodec_free_context(&c_);
    f_=av_frame_alloc(); p_=av_packet_alloc();
  }
  ~jpeg() {avcodec_free_context(&c_); av_frame_free(&f_); av_packet_free(&p_);}
  bool ok() const {return c_&&f_&&p_;}
  bool read(const uint8_t*d,size_t n,picture&out) {
    if (av_new_packet(p_,(int)n)<0) return false;      // with the room libavcodec wants behind it
    std::memcpy(p_->data,d,n);
    const int s=avcodec_send_packet(c_,p_);
    av_packet_unref(p_);
    const bool got=s>=0&&avcodec_receive_frame(c_,f_)>=0;
    if (!got) {avcodec_flush_buffers(c_); return false;}
    const bool good=paint(out);
    av_frame_unref(f_);
    return good;
  }
private:
  bool paint(picture&o) const {
    int sx=0,sy=0; bool gray=false;
    switch (f_->format) {
      case AV_PIX_FMT_YUVJ420P: case AV_PIX_FMT_YUV420P: sx=sy=1; break;
      case AV_PIX_FMT_YUVJ422P: case AV_PIX_FMT_YUV422P: sx=1; break;
      case AV_PIX_FMT_YUVJ440P: case AV_PIX_FMT_YUV440P: sy=1; break;
      case AV_PIX_FMT_YUVJ444P: case AV_PIX_FMT_YUV444P: break;
      case AV_PIX_FMT_GRAY8: gray=true; break;
      default: return false;
    }
    const int w=f_->width,h=f_->height;
    if (w<=0||h<=0||w>shp::MAX_SIDE||h>shp::MAX_SIDE) return false;
    o.w=w; o.h=h; o.px.resize((size_t)w*h);
    auto c=[](int v){return (uint32_t)(v<0?0:v>255?255:v);};
    for (int y=0;y<h;y++) {
      const uint8_t* Y=f_->data[0]+(ptrdiff_t)y*f_->linesize[0];
      const uint8_t* U=gray?nullptr:f_->data[1]+(ptrdiff_t)(y>>sy)*f_->linesize[1];
      const uint8_t* V=gray?nullptr:f_->data[2]+(ptrdiff_t)(y>>sy)*f_->linesize[2];
      uint32_t* to=&o.px[(size_t)y*w];
      for (int x=0;x<w;x++) {                // jpeg's own colors: bt.601, 0 to 255
        const int l=Y[x]*65536+32768,u=gray?0:U[x>>sx]-128,v=gray?0:V[x>>sx]-128;
        to[x]=c((l+91881*v)>>16)<<16|c((l-22554*u-46802*v)>>16)<<8|c((l+116130*u)>>16);
      }
    }
    return true;
  }
  AVCodecContext* c_=nullptr; AVFrame* f_=nullptr; AVPacket* p_=nullptr;
};

// smaller: the mean of what falls on each pixel, so that small text stays readable. larger: in between
void fit(const picture&p,uint32_t*to,int w,int h,int stride) {
  std::vector<int> x0((size_t)w),x1((size_t)w);
  for (int x=0;x<w;x++) {x0[x]=(int)((int64_t)x*p.w/w); x1[x]=std::max(x0[x]+1,(int)((int64_t)(x+1)*p.w/w));}
  if (w>p.w||h>p.h) {
    for (int y=0;y<h;y++) {
      const int64_t fy=std::clamp<int64_t>((2*(int64_t)y+1)*p.h*128/h-128,0,(int64_t)(p.h-1)*256);
      const int a=(int)(fy>>8),b=std::min(a+1,p.h-1),v=(int)(fy&255);
      for (int x=0;x<w;x++) {
        const int64_t fx=std::clamp<int64_t>((2*(int64_t)x+1)*p.w*128/w-128,0,(int64_t)(p.w-1)*256);
        const int l=(int)(fx>>8),r=std::min(l+1,p.w-1),u=(int)(fx&255);
        const uint32_t q[4]={p.px[(size_t)a*p.w+l],p.px[(size_t)a*p.w+r],p.px[(size_t)b*p.w+l],p.px[(size_t)b*p.w+r]};
        uint32_t o=0;
        for (int s=0;s<24;s+=8) {
          auto k=[&](int i){return (int)(q[i]>>s&255);};
          o|=(uint32_t)(((k(0)*(256-u)+k(1)*u)*(256-v)+(k(2)*(256-u)+k(3)*u)*v)>>16)<<s;
        }
        to[(size_t)y*stride+x]=o;
      }
    }
    return;
  }
  for (int y=0;y<h;y++) {
    const int a=(int)((int64_t)y*p.h/h),b=std::max(a+1,(int)((int64_t)(y+1)*p.h/h));
    for (int x=0;x<w;x++) {
      uint32_t r=0,g=0,bl=0,n=0;
      for (int j=a;j<b;j++) for (int i=x0[x];i<x1[x];i++) {
        const uint32_t q=p.px[(size_t)j*p.w+i];
        r+=q>>16&255; g+=q>>8&255; bl+=q&255; n++;
      }
      to[(size_t)y*stride+x]=(r/n)<<16|(g/n)<<8|bl/n;
    }
  }
}

struct box {int x=0,y=0,w=0,h=0; bool in(int a,int b) const {return a>=x&&b>=y&&a<x+w&&b<y+h;}};
class window {
public:
  int run() {
    x11_quiet();
    if (!lock_has_text()) return no("this agent was built without pango (README, \"Showing your screen\")");
    if (!jpeg_.ok()) return no("libavcodec here cannot read jpeg pictures");
    if (!(d_=XOpenDisplay(nullptr))) return no("this desktop shows no x11 windows (xwayland)");
    const int s=DefaultScreen(d_);
    v_=DefaultVisual(d_,s); depth_=DefaultDepth(d_,s);
    if (v_->red_mask!=0xFF0000||v_->blue_mask!=0xFF||(depth_!=24&&depth_!=32)) return no("this x11 screen has unusual colors");
    screen_info m{};
    for (const auto&x:x11_screens(d_)) if (x.w>0&&x.h>0) {m=x; break;}
    if (m.w<=0) {m.w=DisplayWidth(d_,s); m.h=DisplayHeight(d_,s);}
    W=std::max(420,m.w*3/4); H=std::max(260,m.h*3/4);
    w_=XCreateSimpleWindow(d_,RootWindow(d_,s),m.x+(m.w-W)/2,m.y+(m.h-H)/2,(unsigned)W,(unsigned)H,0,0,0);
    XSelectInput(d_,w_,ExposureMask|StructureNotifyMask|ButtonPressMask|KeyPressMask);
    names();
    gc_=XCreateGC(d_,w_,0,nullptr);
    XMapRaised(d_,w_);
    tell(SHOW_READY);
    fcntl(0,F_SETFL,fcntl(0,F_GETFL)|O_NONBLOCK);
    for (;;) {
      while (XPending(d_)) {
        XEvent e;
        XNextEvent(d_,&e);
        if (!event(e)) {tell(SHOW_CLOSED); XCloseDisplay(d_); return 0;}
      }
      if (paint_) draw();
      XFlush(d_);
      pollfd f[2]={{ConnectionNumber(d_),POLLIN,0},{0,POLLIN,0}};
      if (poll(f,2,1000)>0&&f[1].revents&&!hear()) break;
    }
    XCloseDisplay(d_);
    return 0;
  }
private:
  void names() {
    XStoreName(d_,w_,SHOW_TITLE);
    const Atom utf=XInternAtom(d_,"UTF8_STRING",False);
    for (const char*n:{"_NET_WM_NAME","_NET_WM_ICON_NAME"})
      XChangeProperty(d_,w_,XInternAtom(d_,n,False),utf,8,PropModeReplace,(const unsigned char*)SHOW_TITLE,(int)std::strlen(SHOW_TITLE));
    char name[]="computer-inspector";
    XClassHint c{name,name};
    XSetClassHint(d_,w_,&c);
    XSizeHints z{};
    z.flags=PMinSize|PSize; z.min_width=420; z.min_height=260; z.width=W; z.height=H;
    XSetWMNormalHints(d_,w_,&z);
    del_=XInternAtom(d_,"WM_DELETE_WINDOW",False);
    XSetWMProtocols(d_,w_,&del_,1);
  }
  bool event(const XEvent&e) {               // false: closed
    if (e.type==Expose) paint_=true;
    else if (e.type==ConfigureNotify&&(e.xconfigure.width!=W||e.xconfigure.height!=H)) {W=e.xconfigure.width; H=e.xconfigure.height; paint_=true;}
    else if (e.type==ClientMessage&&(Atom)e.xclient.data.l[0]==del_) {ask_=true; paint_=true;}
    else if (e.type==ButtonPress&&ask_&&e.xbutton.button==Button1) {
      if (yes_.in(e.xbutton.x,e.xbutton.y)) return false;
      if (not_.in(e.xbutton.x,e.xbutton.y)) {ask_=false; paint_=true;}
    }
    else if (e.type==KeyPress) {
      XKeyEvent k=e.xkey;
      const KeySym s=XLookupKeysym(&k,0);
      if (ask_&&(s==XK_Escape||s==XK_Return)) {ask_=false; paint_=true;}
      else if (s==XK_F11) full();
    }
    return true;
  }
  void full() {
    XEvent e{};
    e.xclient.type=ClientMessage; e.xclient.window=w_; e.xclient.format=32;
    e.xclient.message_type=XInternAtom(d_,"_NET_WM_STATE",False);
    e.xclient.data.l[0]=2;                   // on if off, off if on
    e.xclient.data.l[1]=(long)XInternAtom(d_,"_NET_WM_STATE_FULLSCREEN",False);
    e.xclient.data.l[3]=1;
    XSendEvent(d_,DefaultRootWindow(d_),False,SubstructureRedirectMask|SubstructureNotifyMask,&e);
  }
  bool hear() {                              // false: the agent closed it, or is gone
    char b[65536];
    for (;;) {
      const ssize_t n=read(0,b,sizeof b);
      if (n<0&&errno==EINTR) continue;
      if (n<0&&(errno==EAGAIN||errno==EWOULDBLOCK)) break;
      if (n<=0) return false;
      in_.append(b,(size_t)n);
      uint32_t len=0;
      while (in_.size()>=4) {
        std::memcpy(&len,in_.data(),4);
        if (!len||len>shp::MAX_JPG) return false;
        if (in_.size()<4+(size_t)len) break;
        const bool ok=jpeg_.read((const uint8_t*)in_.data()+4,len,pic_);
        in_.erase(0,4+(size_t)len);
        if (ok) {draw(); XFlush(d_);}
        tell(ok?SHOW_TAKEN:SHOW_BAD);
      }
    }
    return true;
  }
  void fill(const box&b,uint32_t c) {
    for (int y=std::max(0,b.y);y<std::min(H,b.y+b.h);y++)
      for (int x=std::max(0,b.x);x<std::min(W,b.x+b.w);x++) px_[(size_t)y*W+x]=c;
  }
  void words(const char*t,const box&b,int size,uint32_t c) {
    if (b.w<=0||b.h<=0) return;
    std::vector<uint8_t> a((size_t)b.w*b.h);
    lock_text(t,b.w,b.h,size,a.data());
    for (int y=0;y<b.h;y++) for (int x=0;x<b.w;x++) {
      const int X=b.x+x,Y=b.y+y;
      const uint32_t k=a[(size_t)y*b.w+x];
      if (!k||X<0||Y<0||X>=W||Y>=H) continue;
      uint32_t&p=px_[(size_t)Y*W+X],o=0;
      for (int s=0;s<24;s+=8) o|=((c>>s&255)*k+(p>>s&255)*(255-k))/255<<s;
      p=o;
    }
  }
  void draw() {
    paint_=false;
    if (W<=0||H<=0||W>16384||H>16384) return;
    px_.assign((size_t)W*H,0);
    if (pic_.w) {
      int w=W,h=(int)((int64_t)W*pic_.h/pic_.w);
      if (h>H) {h=H; w=(int)((int64_t)H*pic_.w/pic_.h);}
      w=std::max(1,w); h=std::max(1,h);
      fit(pic_,&px_[(size_t)((H-h)/2)*W+(W-w)/2],w,h,W);
    }
    if (ask_) {                              // in the colors of the student's page
      for (auto&p:px_) p=(p>>1)&0x7F7F7F;
      const int w=std::min(520,W-20),h=236,x=(W-w)/2,y=std::max(0,(H-h)/2),bw=(w-60)/2;
      fill({x,y,w,h},0xFFFFFF);
      words(SHOW_ASK,{x+20,y+18,w-40,64},17,0x182420);
      words(SHOW_MORE,{x+20,y+90,w-40,64},14,0x51625C);
      not_={x+20,y+h-58,bw,40}; yes_={x+40+bw,y+h-58,bw,40};
      fill(not_,0x25705F);
      fill(yes_,0x6B7D77); fill({yes_.x+1,yes_.y+1,yes_.w-2,yes_.h-2},0xFFFFFF);
      words(SHOW_NOT,{not_.x+4,not_.y+9,not_.w-8,26},14,0xFFFFFF);
      words(SHOW_YES,{yes_.x+4,yes_.y+9,yes_.w-8,26},14,0x182420);
    }
    if (XImage* im=XCreateImage(d_,v_,(unsigned)depth_,ZPixmap,0,(char*)px_.data(),(unsigned)W,(unsigned)H,32,0)) {
      XPutImage(d_,w_,gc_,im,0,0,0,0,(unsigned)W,(unsigned)H);
      im->data=nullptr;                      // belongs to px_
      XDestroyImage(im);
    }
  }
  Display* d_=nullptr; Window w_=0; GC gc_=nullptr; Visual* v_=nullptr; int depth_=0; Atom del_=0;
  int W=0,H=0; bool ask_=false,paint_=true;
  box yes_,not_;
  std::vector<uint32_t> px_;
  std::string in_;
  jpeg jpeg_; picture pic_;
};
}
int show_main() {
  static window w;
  return w.run();
}
#else
int show_main() {return no("this agent was built without the libraries for it (README, \"Showing your screen\")");}
#endif
