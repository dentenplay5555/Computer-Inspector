// full-resolution h.264 on linux: the picture comes from the wayland or x11 session (feed_*.cpp),
// the encoder from the system's libavcodec (x264, else openh264), on the cpu
#include "video.hpp"
#include "feed.hpp"
#include "screen_wayland.hpp"
#include <chrono>
#include <cstring>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
}

namespace {
std::string monitor;
int64_t us() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
const AVCodec* find_encoder() {
  const AVCodec* c=avcodec_find_encoder_by_name("libx264");
  return c?c:avcodec_find_encoder_by_name("libopenh264");
}
std::unique_ptr<screen_feed> make_feed() {
#ifdef HAVE_WAYLAND_FEED
  if (on_wayland()) return make_wayland_feed();     // xwayland's root window cannot be read
#endif
#ifdef HAVE_X11_FEED
  if (!on_wayland()) return make_x11_feed();
#endif
  return nullptr;
}

class linux_source: public video_source {
public:
  explicit linux_source(std::unique_ptr<screen_feed> f): feed_(std::move(f)) {}
  ~linux_source() override {close_encoder();}

  bool open(int fps,int kbps,std::string& why) override {
    fps_=fps; kbps_=kbps;
    return feed_->open(fps,c_,crew_,why)&&open_encoder(why);
  }
  got next(bool always,std::string& out,bool& key) override {
    last=cost{};
    const int64_t t0=us();
    if (feed_->take(c_,crew_)==screen_feed::got::unavailable) return got::unavailable;
    const int64_t t1=us();
    if (c_.y0>=c_.y1&&!always&&!want_key_) return got::none;
    last.cap=t1-t0;
    if (!enc_||enc_->width!=c_.w||enc_->height!=c_.h) {    // also when the resolution changed
      std::string why;
      if (!open_encoder(why)) return got::unavailable;
    }
    if (c_.y0<c_.y1) {
      crew_.lines(c_.y0&~1,c_.y1,[this](int a,int b){to_nv12(c_.px.data(),(size_t)c_.w*4,c_.w,c_.h,nv12_.data(),a,b);});
      c_.y0=c_.y1=0;
    }
    const int64_t t2=us();
    last.conv=t2-t1;
    got r=encode(out,key);
    last.enc=us()-t2;
    return r;
  }
  void force_key() override {want_key_=true;}
  void set_kbps(int kbps) override {
    kbps_=kbps;
    if (!enc_) return;
    if (x264()) limits(enc_);                // x264 takes it over with the next picture
    else if (kbps<set_*9/10||kbps>set_*3/2) close_encoder();   // openh264 only when it starts
  }
  int width() const override {return c_.w;}
  int height() const override {return c_.h;}
  std::string name() const override {return feed_->name()+" + "+(enc_?enc_->codec->name:"h.264")+" (cpu)";}

private:
  bool x264() const {return enc_&&std::strcmp(enc_->codec->name,"libx264")==0;}
  void limits(AVCodecContext* e) {
    e->rc_max_rate=(int64_t)kbps_*1000;
    e->rc_buffer_size=kbps_*1000/8;          // an eighth of a second: no single huge frames
    set_=kbps_;
  }
  void close_encoder() {
    avcodec_free_context(&enc_);
    av_frame_free(&pic_);
    av_packet_free(&pkt_);
  }
  bool open_encoder(std::string& why) {
    close_encoder();
    const AVCodec* codec=find_encoder();
    enc_=codec?avcodec_alloc_context3(codec):nullptr;
    pic_=av_frame_alloc();
    pkt_=av_packet_alloc();
    if (!enc_||!pic_||!pkt_) {why="no H.264 encoder in this system's libavcodec"; close_encoder(); return false;}
    const bool x=std::strcmp(codec->name,"libx264")==0;
    nv12_.resize((size_t)c_.w*c_.h*3/2);
    c_.y0=0; c_.y1=c_.h;                     // convert all of it
    if (!x) planar_.resize((size_t)c_.w*c_.h/2);
    enc_->width=c_.w; enc_->height=c_.h;
    enc_->pix_fmt=x?AV_PIX_FMT_NV12:AV_PIX_FMT_YUV420P;
    enc_->time_base={1,1000000};
    enc_->framerate={fps_,1};
    enc_->gop_size=fps_*60;                  // key frames come on request
    enc_->max_b_frames=0;
    enc_->color_range=AVCOL_RANGE_MPEG;
    enc_->colorspace=AVCOL_SPC_BT709;
    enc_->color_primaries=AVCOL_PRI_BT709;
    enc_->color_trc=AVCOL_TRC_BT709;
    enc_->thread_count=std::clamp((int)std::thread::hardware_concurrency()/2,1,4);
    enc_->thread_type=FF_THREAD_SLICE;       // one picture in, one picture out
    limits(enc_);
    if (x) {
      enc_->profile=AV_PROFILE_H264_MAIN;
      av_opt_set(enc_->priv_data,"preset","superfast",0);
      av_opt_set(enc_->priv_data,"tune","zerolatency",0);
      av_opt_set(enc_->priv_data,"crf","20",0);       // sharp text, but never above the limit
      av_opt_set(enc_->priv_data,"forced-idr","1",0);
    } else enc_->bit_rate=(int64_t)kbps_*1000;
    int r=avcodec_open2(enc_,codec,nullptr);
    if (r<0) {
      char b[128]="";
      av_strerror(r,b,sizeof b);
      why=std::string(codec->name)+" refused "+std::to_string(c_.w)+"x"+std::to_string(c_.h)+": "+b;
      close_encoder();
      return false;
    }
    want_key_=true;
    return true;
  }
  static void keep(void*,uint8_t*) {}        // the picture memory is ours, not libavcodec's
  got encode(std::string& out,bool& key) {
    out.clear(); key=false;
    const size_t luma=(size_t)c_.w*c_.h;
    uint8_t* y=nv12_.data();
    pic_->width=c_.w; pic_->height=c_.h; pic_->format=enc_->pix_fmt;
    pic_->pts=us();
    pic_->pict_type=want_key_?AV_PICTURE_TYPE_I:AV_PICTURE_TYPE_NONE;
    pic_->data[0]=y; pic_->linesize[0]=c_.w;
    if (enc_->pix_fmt==AV_PIX_FMT_NV12) {pic_->data[1]=y+luma; pic_->linesize[1]=c_.w;}
    else {
      uint8_t* u=planar_.data();
      uint8_t* v=u+luma/4;
      const uint8_t* uv=y+luma;
      for (size_t i=0;i<luma/4;i++) {u[i]=uv[2*i]; v[i]=uv[2*i+1];}
      pic_->data[1]=u; pic_->data[2]=v;
      pic_->linesize[1]=pic_->linesize[2]=c_.w/2;
    }
    // without a buffer reference libavcodec would copy the whole picture first
    pic_->buf[0]=av_buffer_create(y,nv12_.size(),keep,nullptr,AV_BUFFER_FLAG_READONLY);
    const int r=avcodec_send_frame(enc_,pic_);
    av_buffer_unref(&pic_->buf[0]);
    if (r<0) {close_encoder(); return got::unavailable;}    // made again on the next call
    while (avcodec_receive_packet(enc_,pkt_)==0) {
      out.append((const char*)pkt_->data,(size_t)pkt_->size);
      if (pkt_->flags&AV_PKT_FLAG_KEY) key=true;
      av_packet_unref(pkt_);
    }
    if (out.empty()) return got::none;
    if (key) want_key_=false;
    return got::frame;
  }

  std::unique_ptr<screen_feed> feed_;
  crew crew_;
  canvas c_;
  std::vector<uint8_t> nv12_,planar_;
  int fps_=30,kbps_=8000,set_=0;
  bool want_key_=true;
  AVCodecContext* enc_=nullptr;
  AVFrame* pic_=nullptr;
  AVPacket* pkt_=nullptr;
};
}

void set_monitor(const std::string& name) {monitor=name;}
const std::string& wanted_monitor() {return monitor;}

std::unique_ptr<video_source> make_video_source() {
  av_log_set_level(AV_LOG_ERROR);
  if (!find_encoder()) return nullptr;
  auto f=make_feed();
  return f?std::make_unique<linux_source>(std::move(f)):nullptr;
}
