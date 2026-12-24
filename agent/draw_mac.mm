// the drawing window on macos (agent --draw-window, see draw_posix.cpp): see-through, over
// everything on that display, and the mouse goes through it
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "draw.hpp"
#include <string>
#include <unistd.h>
#include <vector>

namespace {
void answer(const std::string& a) {(void)!write(1,(a+"\n").data(),a.size()+1);}
NSWindow* win=nil;
uint32_t display=0;
sketch sk;
std::vector<uint32_t> px;
int W=0,H=0,todo=0;                          // todo: what sketch::feed said, the most of it
bool due=false;                              // a paint is coming

NSScreen* screen() {
  for (NSScreen* s in NSScreen.screens)
    if ([s.deviceDescription[@"NSScreenNumber"] unsignedIntValue]==display) return s;
  return nil;
}
void show() {
  due=false;
  if (todo==2) sk.paint_all(px.data(),W,H,W); else if (todo==1) sk.paint_new(px.data(),W,H,W);
  todo=0;
  CGColorSpaceRef cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c=CGBitmapContextCreate(px.data(),(size_t)W,(size_t)H,8,(size_t)W*4,cs,kCGImageAlphaPremultipliedFirst|kCGBitmapByteOrder32Little);
  CGColorSpaceRelease(cs);
  CGImageRef i=c?CGBitmapContextCreateImage(c):nullptr;
  if (c) CGContextRelease(c);
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  win.contentView.layer.contents=(__bridge id)i;
  [CATransaction commit];
  if (i) CGImageRelease(i);
}
void later(int k) {
  todo=std::max(todo,k);
  if (!todo||due) return;
  due=true;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,15*NSEC_PER_MSEC),dispatch_get_main_queue(),^{show();});   // 60 a second at most
}
bool place() {
  NSScreen* s=screen();
  if (!s) return false;
  const CGFloat z=s.backingScaleFactor;
  W=(int)(s.frame.size.width*z); H=(int)(s.frame.size.height*z);
  px.assign((size_t)W*H,0);
  [win setFrame:s.frame display:NO];
  todo=2;
  show();
  return true;
}
}

bool draw_supported() {return true;}

int draw_main(const std::vector<std::string>& a) {
  @autoreleasepool {
    display=a.empty()?0:(uint32_t)strtoul(a[0].c_str(),nullptr,10);
    [NSApplication sharedApplication];
    NSApp.activationPolicy=NSApplicationActivationPolicyAccessory;   // not in the dock
    NSScreen* s=screen();
    if (!s) {answer("no that display is gone"); return 1;}
    win=[[NSWindow alloc] initWithContentRect:s.frame styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    win.releasedWhenClosed=NO;
    win.opaque=NO;
    win.backgroundColor=NSColor.clearColor;
    win.hasShadow=NO;
    win.ignoresMouseEvents=YES;
    win.level=NSScreenSaverWindowLevel;
    win.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorStationary|
      NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorIgnoresCycle;
    win.hidesOnDeactivate=NO;
    win.animationBehavior=NSWindowAnimationBehaviorNone;
    win.contentView.wantsLayer=YES;
    win.contentView.layer.contentsGravity=kCAGravityResize;
    place();
    [win orderFrontRegardless];
    [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil
      queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*){if (!place()) _exit(0);}];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
      std::string line;
      char b[4096];
      for (ssize_t n;(n=read(0,b,sizeof b))>0;)
        for (ssize_t i=0;i<n;i++) {
          if (b[i]!='\n') {if (line.size()<65536) line+=b[i]; continue;}
          std::string l=std::move(line);
          line.clear();
          dispatch_async(dispatch_get_main_queue(),^{later(sk.feed(l));});
        }
      _exit(0);                              // the agent closed it, or is gone
    });
    answer("ok");
    [NSApp run];
  }
  return 0;
}
