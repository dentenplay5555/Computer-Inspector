// screen capture on macos with screencapturekit (cgdisplaycreateimage is gone from the
// macos 15+ sdk). needs the screen recording permission for the app that starts the agent
// (terminal, or the agent itself when started another way)
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "lock.hpp"
#include "screen.hpp"
#include "screens.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

namespace {
int64_t now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
// what a completion handler hands back; shared so a late answer after a timeout is harmless
struct reply_t {
  dispatch_semaphore_t done=dispatch_semaphore_create(0);
  NSArray<SCDisplay*>* displays=nil;
  NSArray<SCWindow*>* windows=nil;
  CGImageRef image=nullptr;
  NSString* error=nil;
  ~reply_t() {if (image) CGImageRelease(image);}
};
constexpr int64_t WAIT_NS=3*(int64_t)NSEC_PER_SEC;

NSArray<SCWindow*>* covers=@[];               // of the classroom lock: the teacher sees what is underneath

// all displays; empty if there is none or no permission
NSArray<SCDisplay*>* find_displays(NSString*__strong* why) API_AVAILABLE(macos(14.0)) {
  auto r=std::make_shared<reply_t>();
  [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:YES
    completionHandler:^(SCShareableContent* c,NSError* e) {
      r->displays=c.displays;
      r->windows=c.windows;
      if (e) r->error=e.localizedDescription;
      dispatch_semaphore_signal(r->done);
    }];
  if (dispatch_semaphore_wait(r->done,dispatch_time(DISPATCH_TIME_NOW,WAIT_NS))) {*why=@"timed out"; return nil;}
  if (!r->displays.count) *why=r->error?r->error:@"no display";
  NSMutableArray<SCWindow*>* own=[NSMutableArray new];
  const int lock=lock_pid();
  for (SCWindow* w in r->windows) if (lock&&w.owningApplication.processID==lock) [own addObject:w];
  covers=own;
  return r->displays;
}
// one display drawn into its place; points, not retina pixels: at most 640 are sent anyway
bool draw(SCDisplay* d,CGContextRef ctx,CGRect all) API_AVAILABLE(macos(14.0)) {
  const CGRect at=CGDisplayBounds(d.displayID);
  SCStreamConfiguration* cfg=[SCStreamConfiguration new];
  cfg.width=(size_t)at.size.width;
  cfg.height=(size_t)at.size.height;
  cfg.showsCursor=YES;
  auto r=std::make_shared<reply_t>();
  [SCScreenshotManager captureImageWithFilter:[[SCContentFilter alloc] initWithDisplay:d excludingWindows:covers] configuration:cfg
    completionHandler:^(CGImageRef img,NSError* e) {
      if (img) r->image=CGImageRetain(img);
      if (e) r->error=e.localizedDescription;
      dispatch_semaphore_signal(r->done);
    }];
  if (dispatch_semaphore_wait(r->done,dispatch_time(DISPATCH_TIME_NOW,WAIT_NS))||!r->image) return false;
  // the context counts from the bottom
  CGContextDrawImage(ctx,CGRectMake(at.origin.x-all.origin.x,CGRectGetMaxY(all)-CGRectGetMaxY(at),at.size.width,at.size.height),r->image);
  return true;
}
// what the list of displays was made for: changes when one comes, goes or moves
std::vector<CGRect> places() {
  std::vector<CGRect> v;
  for (const auto& s:list_screens()) v.push_back(CGDisplayBounds((CGDirectDisplayID)std::stoul(s.id)));
  return v;
}
}

bool grab(std::vector<uint8_t>& rgb,int& w,int& h) {
  if (@available(macOS 14.0,*)) {
    @autoreleasepool {
      // the stream thread is the only caller, so plain statics are enough
      static NSArray<SCDisplay*>* displays=nil;
      static std::vector<CGRect> made_for;
      static int64_t next_try=0;
      static int lock=0;
      static bool told=false;
      const auto now=places();
      if (now.size()!=made_for.size()||!std::equal(now.begin(),now.end(),made_for.begin(),CGRectEqualToRect)) displays=nil;
      // the cover's windows have to be looked up again, also after it was made anew
      if (lock!=lock_pid()) {lock=lock_pid(); displays=nil;}
      if (!displays.count) {
        if (now_ms()<next_try) return false;
        NSString* why=nil;
        displays=find_displays(&why);
        if (!displays.count) {
          next_try=now_ms()+5000;            // do not ask the system every frame
          if (!told) {
            told=true;
            std::fprintf(stderr,"[stream] cannot capture the screen (%s). Allow screen recording for the app "
              "that runs the agent: System Settings > Privacy & Security > Screen & System Audio Recording, "
              "then start the agent again\n",why?why.UTF8String:"?");
          }
          return false;
        }
        made_for=now;
      }
      CGRect all=CGRectNull;
      for (SCDisplay* d in displays) all=CGRectUnion(all,CGDisplayBounds(d.displayID));
      w=(int)all.size.width;
      h=(int)all.size.height;
      if (w<=0||h<=0||w>32768||h>32768) {displays=nil; return false;}
      // draw into a known layout (rgbx, top row first), whatever the images' own format is
      std::vector<uint8_t> rgbx((size_t)w*h*4);
      CGColorSpaceRef cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
      CGContextRef ctx=CGBitmapContextCreate(rgbx.data(),w,h,8,(size_t)w*4,cs,
        kCGImageAlphaNoneSkipLast|kCGBitmapByteOrder32Big);
      CGColorSpaceRelease(cs);
      if (!ctx) return false;
      bool any=false;
      for (SCDisplay* d in displays) any=draw(d,ctx,all)||any;
      CGContextRelease(ctx);
      if (!any) {displays=nil; return false;}      // permission withdrawn, say: look again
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
