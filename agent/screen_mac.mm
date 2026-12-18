// screen capture on macos with screencapturekit (cgdisplaycreateimage is gone from the
// macos 15+ sdk). needs the screen recording permission for the app that starts the agent
// (terminal, or the agent itself when started another way)
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "screen.hpp"
#include <chrono>
#include <cstdio>
#include <memory>

namespace {
int64_t now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
// what a completion handler hands back; shared so a late answer after a timeout is harmless
struct reply_t {
  dispatch_semaphore_t done=dispatch_semaphore_create(0);
  SCDisplay* display=nil;
  CGImageRef image=nullptr;
  NSString* error=nil;
  ~reply_t() {if (image) CGImageRelease(image);}
};
constexpr int64_t WAIT_NS=3*(int64_t)NSEC_PER_SEC;

// the main display (or the first one); nil if there is none or no permission
SCDisplay* find_display(NSString*__strong* why) API_AVAILABLE(macos(14.0)) {
  auto r=std::make_shared<reply_t>();
  [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:YES
    completionHandler:^(SCShareableContent* c,NSError* e) {
      if (c) {
        for (SCDisplay* d in c.displays) if (d.displayID==CGMainDisplayID()) r->display=d;
        if (!r->display&&c.displays.count) r->display=c.displays.firstObject;
      }
      if (e) r->error=e.localizedDescription;
      dispatch_semaphore_signal(r->done);
    }];
  if (dispatch_semaphore_wait(r->done,dispatch_time(DISPATCH_TIME_NOW,WAIT_NS))) {*why=@"timed out"; return nil;}
  if (!r->display) *why=r->error?r->error:@"no display";
  return r->display;
}
}

bool grab(std::vector<uint8_t>& rgb,int& w,int& h) {
  if (@available(macOS 14.0,*)) {
    @autoreleasepool {
      // the stream thread is the only caller, so plain statics are enough
      static SCDisplay* display=nil;
      static SCContentFilter* filter=nil;
      static int64_t next_try=0;
      static bool told=false;
      if (!filter) {
        if (now_ms()<next_try) return false;
        NSString* why=nil;
        display=find_display(&why);
        if (!display) {
          next_try=now_ms()+5000;            // do not ask the system every frame
          if (!told) {
            told=true;
            std::fprintf(stderr,"[stream] cannot capture the screen (%s). Allow screen recording for the app "
              "that runs the agent: System Settings > Privacy & Security > Screen & System Audio Recording, "
              "then start the agent again\n",why?why.UTF8String:"?");
          }
          return false;
        }
        filter=[[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
      }
      // points, not retina pixels: the stream sends at most 640 wide anyway
      SCStreamConfiguration* cfg=[SCStreamConfiguration new];
      cfg.width=(size_t)display.width;
      cfg.height=(size_t)display.height;
      cfg.showsCursor=YES;
      auto r=std::make_shared<reply_t>();
      [SCScreenshotManager captureImageWithFilter:filter configuration:cfg
        completionHandler:^(CGImageRef img,NSError* e) {
          if (img) r->image=CGImageRetain(img);
          if (e) r->error=e.localizedDescription;
          dispatch_semaphore_signal(r->done);
        }];
      if (dispatch_semaphore_wait(r->done,dispatch_time(DISPATCH_TIME_NOW,WAIT_NS))||!r->image) {
        filter=nil; display=nil;             // display changed or permission withdrawn: look again
        return false;
      }
      w=(int)CGImageGetWidth(r->image);
      h=(int)CGImageGetHeight(r->image);
      if (w<=0||h<=0) return false;
      // draw into a known layout (rgbx, top row first), whatever the image's own format is
      std::vector<uint8_t> rgbx((size_t)w*h*4);
      CGColorSpaceRef cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
      CGContextRef ctx=CGBitmapContextCreate(rgbx.data(),w,h,8,(size_t)w*4,cs,
        kCGImageAlphaNoneSkipLast|kCGBitmapByteOrder32Big);
      CGColorSpaceRelease(cs);
      if (!ctx) return false;
      CGContextDrawImage(ctx,CGRectMake(0,0,w,h),r->image);
      CGContextRelease(ctx);
      rgb.resize((size_t)w*h*3);
      for (size_t i=0,n=(size_t)w*h;i<n;i++) {
        rgb[3*i]=rgbx[4*i]; rgb[3*i+1]=rgbx[4*i+1]; rgb[3*i+2]=rgbx[4*i+2];
      }
      return true;
    }
  }
  static bool told=false;
  if (!told) {told=true; std::fprintf(stderr,"[stream] screen viewing needs macOS 14 or newer\n");}
  return false;
}
