// full-resolution h.264 on macos: screencapturekit hands over nv12 pictures of the main display,
// videotoolbox encodes them (on the graphics chip where it can). needs the screen recording
// permission, like screen_mac.mm
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <VideoToolbox/VideoToolbox.h>
#include "video.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

namespace {
int64_t us() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
constexpr int64_t WAIT_NS=3*(int64_t)NSEC_PER_SEC;
const char* const NO_PERMISSION="macOS has not allowed screen recording for the agent yet (System Settings > "
  "Privacy & Security > Screen & System Audio Recording), then start the agent again";

// the main display in real pixels (a retina screen has more of them than its "looks like" size)
struct shape {
  CGDirectDisplayID id=0;
  int w=0,h=0;
  bool operator==(const shape& o) const {return id==o.id&&w==o.w&&h==o.h;}
};
shape main_shape() {
  shape s;
  s.id=CGMainDisplayID();
  if (CGDisplayModeRef m=CGDisplayCopyDisplayMode(s.id)) {
    s.w=(int)CGDisplayModeGetPixelWidth(m)&~1;
    s.h=(int)CGDisplayModeGetPixelHeight(m)&~1;
    CGDisplayModeRelease(m);
  }
  return s;
}
// locked, or another user is at the screen
bool locked() {
  CFDictionaryRef d=CGSessionCopyCurrentDictionary();
  if (!d) return true;
  auto is=[&](CFStringRef k) {
    auto v=(CFBooleanRef)CFDictionaryGetValue(d,k);
    return v&&CFGetTypeID(v)==CFBooleanGetTypeID()&&CFBooleanGetValue(v);
  };
  const bool r=is(CFSTR("CGSSessionScreenIsLocked"))||!is(kCGSessionOnConsoleKey);
  CFRelease(d);
  return r;
}
}

// keeps the newest picture of the display
API_AVAILABLE(macos(13.0))
@interface ci_catcher: NSObject<SCStreamOutput,SCStreamDelegate> {
  std::mutex mu_;
  CVPixelBufferRef pic_;
  bool fresh_,ended_;
}
- (CVPixelBufferRef)take:(bool*)fresh;       // retained, nullptr if there is none yet
- (bool)ended;
@end
@implementation ci_catcher
- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sb ofType:(SCStreamOutputType)type {
  (void)stream;
  if (type!=SCStreamOutputTypeScreen||!CMSampleBufferIsValid(sb)) return;
  CVPixelBufferRef p=CMSampleBufferGetImageBuffer(sb);
  if (!p) return;                            // nothing changed: no picture comes with it
  auto all=(__bridge NSArray*)CMSampleBufferGetSampleAttachmentsArray(sb,false);
  NSNumber* st=all.count?((NSDictionary*)all[0])[SCStreamFrameInfoStatus]:nil;
  if (st&&st.integerValue!=SCFrameStatusComplete&&st.integerValue!=SCFrameStatusStarted) return;
  CVPixelBufferRetain(p);
  CVPixelBufferRef old;
  {std::lock_guard<std::mutex> l(mu_); old=pic_; pic_=p; fresh_=true;}
  if (old) CVPixelBufferRelease(old);
}
- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
  (void)stream; (void)error;
  std::lock_guard<std::mutex> l(mu_);
  ended_=true;
}
- (CVPixelBufferRef)take:(bool*)fresh {
  std::lock_guard<std::mutex> l(mu_);
  *fresh=fresh_;
  fresh_=false;
  return pic_?CVPixelBufferRetain(pic_):nullptr;
}
- (bool)ended {std::lock_guard<std::mutex> l(mu_); return ended_;}
- (void)dealloc {if (pic_) CVPixelBufferRelease(pic_);}
@end

namespace {
void set(VTCompressionSessionRef e,CFStringRef k,id v) {VTSessionSetProperty(e,k,(__bridge CFTypeRef)v);}
// low: the mode made for calls and screen sharing (one picture in, one out). nullptr if refused
VTCompressionSessionRef make_encoder(int w,int h,int fps,bool low,OSStatus& r) {
  NSDictionary* spec=@{(__bridge NSString*)(low?kVTVideoEncoderSpecification_EnableLowLatencyRateControl:
    kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder):@YES};
  VTCompressionSessionRef e=nullptr;
  r=VTCompressionSessionCreate(nullptr,w,h,kCMVideoCodecType_H264,(__bridge CFDictionaryRef)spec,nullptr,nullptr,nullptr,nullptr,&e);
  if (r!=noErr) return nullptr;
  set(e,kVTCompressionPropertyKey_RealTime,@YES);
  set(e,kVTCompressionPropertyKey_AllowFrameReordering,@NO);
  set(e,kVTCompressionPropertyKey_ProfileLevel,(__bridge NSString*)(low?kVTProfileLevel_H264_High_AutoLevel:kVTProfileLevel_H264_Main_AutoLevel));
  set(e,kVTCompressionPropertyKey_ExpectedFrameRate,@(fps));
  set(e,kVTCompressionPropertyKey_MaxKeyFrameInterval,@(fps*60));          // key frames come on request
  set(e,kVTCompressionPropertyKey_ColorPrimaries,(__bridge NSString*)kCVImageBufferColorPrimaries_ITU_R_709_2);
  set(e,kVTCompressionPropertyKey_TransferFunction,(__bridge NSString*)kCVImageBufferTransferFunction_ITU_R_709_2);
  set(e,kVTCompressionPropertyKey_YCbCrMatrix,(__bridge NSString*)kCVImageBufferYCbCrMatrix_ITU_R_709_2);
  if (!low) set(e,kVTCompressionPropertyKey_MaxFrameDelayCount,@0);
  r=VTCompressionSessionPrepareToEncodeFrames(e);
  if (r==noErr) return e;
  VTCompressionSessionInvalidate(e);
  CFRelease(e);
  return nullptr;
}

// makes the low-latency encoder on a thread of its own: nearly always that takes no time, but
// some graphics drivers need ten seconds, and the view should not wait for it. such a slow one
// is kept for the next view
class workshop {
public:
  // when the agent starts: finds out whether this is a slow one, and has it ready if so
  void warm(int w,int h,int fps) {
    {std::lock_guard<std::mutex> l(mu_); if (busy_||done_) return; warm_=true;}
    if (auto e=get(w,h,fps,0)) back(e,w,h,fps);
  }
  // the encoder if it is ready; asks for it if nobody did. waits at most ms
  VTCompressionSessionRef get(int w,int h,int fps,int ms) {
    std::unique_lock<std::mutex> l(mu_);
    const spec_t s{w,h,fps};
    if (!busy_&&!done_&&!(s==refused_)) {
      busy_=true;
      std::thread([this,s]{
        @autoreleasepool {
          const int64_t t=us();
          OSStatus r=noErr;
          VTCompressionSessionRef e=make_encoder(s.w,s.h,s.fps,true,r);
          std::lock_guard<std::mutex> g(mu_);
          busy_=false; done_=e; is_=s;
          if (!e) refused_=s;
          else slow_=us()-t>1000000;
          if (e&&warm_&&!slow_) {end(e); done_=nullptr;}      // quick to make again: keeps nothing
          warm_=false;
        }
        cv_.notify_all();
      }).detach();
    }
    if (ms>0) warm_=false;                   // it is wanted now
    cv_.wait_for(l,std::chrono::milliseconds(ms),[&]{return !busy_;});
    if (!done_) return nullptr;
    VTCompressionSessionRef e=done_;
    done_=nullptr;
    if (is_==s) return e;
    end(e);                                  // for another resolution
    return nullptr;
  }
  void back(VTCompressionSessionRef e,int w,int h,int fps) {
    std::lock_guard<std::mutex> l(mu_);
    if (!slow_||busy_||done_) {end(e); return;}
    done_=e; is_={w,h,fps};
  }
private:
  struct spec_t {
    int w=0,h=0,fps=0;
    bool operator==(const spec_t& o) const {return w==o.w&&h==o.h&&fps==o.fps;}
  };
  static void end(VTCompressionSessionRef e) {VTCompressionSessionInvalidate(e); CFRelease(e);}
  std::mutex mu_;
  std::condition_variable cv_;
  VTCompressionSessionRef done_=nullptr;
  spec_t is_,refused_;
  bool busy_=false,slow_=false,warm_=false;
};
workshop& shop() {static auto* w=new workshop; return *w;}   // never destroyed: its thread may still run at exit

// what a completion handler hands back; shared so a late answer after a timeout is harmless
struct reply_t {
  dispatch_semaphore_t done=dispatch_semaphore_create(0);
  SCDisplay* display=nil;
  NSString* error=nil;
};

class API_AVAILABLE(macos(13.0)) mac_source: public video_source {
public:
  ~mac_source() override {close_encoder(); close_stream(); if (pic_) CVPixelBufferRelease(pic_);}

  bool open(int fps,int kbps,std::string& why) override {
    fps_=fps; kbps_=kbps;
    if (!CGPreflightScreenCaptureAccess()) {
      CGRequestScreenCaptureAccess();        // the system's own question, the first time only
      why=NO_PERMISSION;
      return false;
    }
    if (locked()) {at_=main_shape(); return at_.w>0||(why="no display",false);}   // begins when unlocked
    return open_stream(why)&&open_encoder(why);
  }
  got next(bool always,std::string& out,bool& key) override {
    @autoreleasepool {
      last=cost{};
      const int64_t t0=us();
      if (t0>look_at_) {                     // four times a second: still the same screen?
        look_at_=t0+250000;
        away_=locked();
        if (!away_&&stream_&&([catcher_ ended]||!(main_shape()==at_))) close_stream();
      }
      if (away_) {close_stream(); return got::unavailable;}
      if (!stream_) {
        std::string why;
        if (t0<retry_at_) return got::unavailable;
        retry_at_=t0+1000000;
        if (!open_stream(why)) return got::unavailable;
      }
      bool fresh=false;
      CVPixelBufferRef p=[catcher_ take:&fresh];
      if (!p) return t0-opened_at_>3000000?got::unavailable:got::none;    // the first one is on its way
      if (pic_) CVPixelBufferRelease(pic_);
      pic_=p;
      if (!fresh&&!always&&!want_key_) return got::none;
      w_=(int)CVPixelBufferGetWidth(p); h_=(int)CVPixelBufferGetHeight(p);
      if (!enc_||enc_w_!=w_||enc_h_!=h_) {
        std::string why;
        if (!open_encoder(why)) return got::unavailable;
      }
      if (!low_&&t0>swap_at_) {              // is the better encoder ready by now?
        swap_at_=t0+250000;
        if (auto e=shop().get(enc_w_,enc_h_,fps_,0)) {
          close_encoder();
          use(e,true,w_,h_);
          std::fprintf(stderr,"[remote] now %s, low latency\n",name().c_str());
        }
      }
      const int64_t t1=us();
      last.cap=t1-t0;
      got r=encode(out,key);
      last.enc=us()-t1;
      return r;
    }
  }
  void force_key() override {want_key_=true;}
  void set_kbps(int kbps) override {kbps_=kbps; if (enc_) limits();}
  int width() const override {return w_?w_:at_.w;}
  int height() const override {return h_?h_:at_.h;}
  std::string name() const override {
    return std::string("screencapturekit + videotoolbox (")+(enc_?hw_?"graphics chip":"cpu":"starting")+")";
  }

private:
  void close_stream() {
    if (!stream_) return;
    SCStream* s=stream_;
    stream_=nil;
    auto r=std::make_shared<reply_t>();
    [s stopCaptureWithCompletionHandler:^(NSError*){dispatch_semaphore_signal(r->done);}];
    dispatch_semaphore_wait(r->done,dispatch_time(DISPATCH_TIME_NOW,WAIT_NS));
    catcher_=nil;
    want_key_=true;
  }
  bool open_stream(std::string& why) {
    @autoreleasepool {
      close_stream();
      at_=main_shape();
      auto r=std::make_shared<reply_t>();
      const CGDirectDisplayID id=at_.id;
      [SCShareableContent getShareableContentExcludingDesktopWindows:NO onScreenWindowsOnly:YES
        completionHandler:^(SCShareableContent* c,NSError* e) {
          for (SCDisplay* d in c.displays) if (d.displayID==id) r->display=d;
          if (e) r->error=e.localizedDescription;
          dispatch_semaphore_signal(r->done);
        }];
      if (dispatch_semaphore_wait(r->done,dispatch_time(DISPATCH_TIME_NOW,WAIT_NS))) {why="ScreenCaptureKit does not answer"; return false;}
      if (!r->display||at_.w<16||at_.h<16) {why=r->error?r->error.UTF8String:"no display"; return false;}
      SCStreamConfiguration* c=[SCStreamConfiguration new];
      c.width=(size_t)at_.w; c.height=(size_t)at_.h;
      c.pixelFormat=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
      c.colorMatrix=kCVImageBufferYCbCrMatrix_ITU_R_709_2;
      c.colorSpaceName=kCGColorSpaceITUR_709;
      c.minimumFrameInterval=CMTimeMake(1,fps_*2);     // exactly 1/fps drops pictures now and then
      c.queueDepth=6;                        // one is kept here, one may be in the encoder
      c.showsCursor=YES;
      SCContentFilter* f=[[SCContentFilter alloc] initWithDisplay:r->display excludingWindows:@[]];
      catcher_=[ci_catcher new];
      SCStream* s=[[SCStream alloc] initWithFilter:f configuration:c delegate:catcher_];
      NSError* e=nil;
      if (![s addStreamOutput:catcher_ type:SCStreamOutputTypeScreen sampleHandlerQueue:q_ error:&e]) {
        why=e?e.localizedDescription.UTF8String:"cannot read the screen";
        return false;
      }
      auto g=std::make_shared<reply_t>();
      [s startCaptureWithCompletionHandler:^(NSError* x) {
        if (x) g->error=x.localizedDescription;
        dispatch_semaphore_signal(g->done);
      }];
      if (dispatch_semaphore_wait(g->done,dispatch_time(DISPATCH_TIME_NOW,WAIT_NS))) {why="the screen capture does not start"; return false;}
      if (g->error) {why=g->error.UTF8String; return false;}
      stream_=s;
      opened_at_=us();
      want_key_=true;
      return true;
    }
  }

  void close_encoder(bool broken=false) {
    if (!enc_) return;
    if (low_&&!broken) shop().back(enc_,enc_w_,enc_h_,fps_);
    else {VTCompressionSessionInvalidate(enc_); CFRelease(enc_);}
    enc_=nullptr;
  }
  void limits() {
    set(enc_,kVTCompressionPropertyKey_AverageBitRate,@((int64_t)kbps_*1000));
    // no single huge frames: at most a quarter of a second's worth in an eighth
    if (!low_) set(enc_,kVTCompressionPropertyKey_DataRateLimits,@[@((int64_t)kbps_*1000/8/4),@0.125]);
  }
  void use(VTCompressionSessionRef e,bool low,int w,int h) {
    enc_=e; low_=low; enc_w_=w; enc_h_=h;
    limits();
    CFBooleanRef hw=nullptr;
    VTSessionCopyProperty(enc_,kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder,nullptr,&hw);
    hw_=hw&&CFBooleanGetValue(hw);
    if (hw) CFRelease(hw);
    want_key_=true;
  }
  bool open_encoder(std::string& why) {
    close_encoder();
    const int w=w_?w_:at_.w,h=h_?h_:at_.h;
    if (auto e=shop().get(w,h,fps_,700)) {use(e,true,w,h); return true;}
    OSStatus r=noErr;
    if (auto e=make_encoder(w,h,fps_,false,r)) {use(e,false,w,h); return true;}
    why="the H.264 encoder refused "+std::to_string(w)+"x"+std::to_string(h)+" ("+std::to_string(r)+")";
    return false;
  }
  // length-prefixed units -> start codes; a key frame gets its sps and pps in front
  static bool annexb(CMSampleBufferRef sb,std::string& out,bool& key) {
    static const char START[4]={0,0,0,1};
    CFArrayRef all=CMSampleBufferGetSampleAttachmentsArray(sb,false);
    auto a=all&&CFArrayGetCount(all)?(CFDictionaryRef)CFArrayGetValueAtIndex(all,0):nullptr;
    auto no=a?(CFBooleanRef)CFDictionaryGetValue(a,kCMSampleAttachmentKey_NotSync):nullptr;
    key=!no||!CFBooleanGetValue(no);
    CMFormatDescriptionRef f=CMSampleBufferGetFormatDescription(sb);
    size_t sets=0;
    int len=4;
    if (!f||CMVideoFormatDescriptionGetH264ParameterSetAtIndex(f,0,nullptr,nullptr,&sets,&len)!=noErr) return false;
    for (size_t i=0;key&&i<sets;i++) {
      const uint8_t* p=nullptr;
      size_t n=0;
      if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(f,i,&p,&n,nullptr,nullptr)!=noErr) return false;
      out.append(START,4); out.append((const char*)p,n);
    }
    CMBlockBufferRef b=CMSampleBufferGetDataBuffer(sb);
    if (!b||len<1||len>4) return false;
    const size_t total=CMBlockBufferGetDataLength(b);
    std::string d(total,'\0');
    if (!total||CMBlockBufferCopyDataBytes(b,0,total,&d[0])!=noErr) return false;
    for (size_t i=0;i+(size_t)len<=total;) {
      size_t n=0;
      for (int k=0;k<len;k++) n=n<<8|(uint8_t)d[i+(size_t)k];
      i+=(size_t)len;
      if (n>total-i) return false;
      out.append(START,4); out.append(d,i,n);
      i+=n;
    }
    return true;
  }
  got encode(std::string& out,bool& key) {
    out.clear(); key=false;
    struct result {std::mutex mu; std::string data; bool key=false,bad=false;};
    auto res=std::make_shared<result>();
    const int64_t now=std::max(us(),pts_+1);
    pts_=now;
    NSDictionary* opt=want_key_?@{(__bridge NSString*)kVTEncodeFrameOptionKey_ForceKeyFrame:@YES}:nil;
    OSStatus r=VTCompressionSessionEncodeFrameWithOutputHandler(enc_,pic_,CMTimeMake(now,1000000),kCMTimeInvalid,
      (__bridge CFDictionaryRef)opt,nullptr,^(OSStatus s,VTEncodeInfoFlags,CMSampleBufferRef sb) {
        std::lock_guard<std::mutex> l(res->mu);
        bool k=false;
        if (s!=noErr||(sb&&!annexb(sb,res->data,k))) res->bad=true;
        else if (sb&&k) res->key=true;       // sb is null when the encoder left the picture out
      });
    if (r==noErr) r=VTCompressionSessionCompleteFrames(enc_,CMTimeMake(now,1000000));
    std::lock_guard<std::mutex> l(res->mu);
    if (r!=noErr||res->bad) {close_encoder(true); return got::unavailable;}      // made again on the next call
    if (res->data.empty()) return got::none;
    out=std::move(res->data); key=res->key;
    if (key) want_key_=false;
    return got::frame;
  }

  dispatch_queue_t q_=dispatch_queue_create("ci.screen",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INTERACTIVE,0));
  SCStream* stream_=nil;
  ci_catcher* catcher_=nil;
  CVPixelBufferRef pic_=nullptr;             // the newest one, also sent again while nothing changes
  VTCompressionSessionRef enc_=nullptr;
  shape at_;
  int w_=0,h_=0,enc_w_=0,enc_h_=0,fps_=60,kbps_=8000;
  int64_t look_at_=0,retry_at_=0,opened_at_=0,swap_at_=0,pts_=0;
  bool away_=false,want_key_=true,low_=false,hw_=false;
};
}

std::unique_ptr<video_source> make_video_source() {
  if (@available(macOS 13.0,*)) {
    static const bool once=[]{
      const shape s=main_shape();
      if (s.w>=16&&s.h>=16) shop().warm(s.w,s.h,60);
      return true;
    }();
    (void)once;
    return std::make_unique<mac_source>();
  }
  return nullptr;
}
