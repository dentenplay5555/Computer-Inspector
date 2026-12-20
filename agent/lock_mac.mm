// the cover on macos (agent --lock-window, see lock_posix.cpp): a window over every display,
// and an event tap that swallows the student's mouse and keyboard. the tap needs the
// accessibility permission, like the teacher's mouse and keyboard
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include "input.hpp"
#include "lock.hpp"
#include <string>
#include <unistd.h>
#include <vector>

namespace {
NSMutableArray<NSWindow*>* covers=nil;
CFMachPortRef tap=nullptr;
CGEventFlags held=0;                         // modifier keys that still count as pressed
bool teacher=false;
std::string words;
CGPoint at={0,0};                            // where the pointer belongs: as it was, or where the teacher put it
NSRunningApplication* before=nil;            // what the student was using
constexpr uint64_t MODS=kCGEventFlagMaskShift|kCGEventFlagMaskControl|kCGEventFlagMaskAlternate|kCGEventFlagMaskCommand;

void answer(const std::string& a) {(void)!write(1,(a+"\n").data(),a.size()+1);}

CGEventRef on_event(CGEventTapProxy,CGEventType t,CGEventRef e,void*) {
  if (t==kCGEventTapDisabledByTimeout||t==kCGEventTapDisabledByUserInput) {
    CGEventTapEnable(tap,true);
    return e;
  }
  if (CGEventGetIntegerValueField(e,kCGEventSourceUserData)==(int64_t)INPUT_TAG) {
    if (t==kCGEventMouseMoved||t==kCGEventLeftMouseDragged||t==kCGEventRightMouseDragged||t==kCGEventOtherMouseDragged) at=CGEventGetLocation(e);
    return e;
  }
  switch (t) {
    // letting go of what was held when the lock came, or it would stay pressed
    case kCGEventKeyUp: case kCGEventLeftMouseUp: case kCGEventRightMouseUp: case kCGEventOtherMouseUp: return e;
    case kCGEventFlagsChanged: {
      const CGEventFlags f=CGEventGetFlags(e)&MODS;
      if (f&~held) return nullptr;
      held=f;
      return e;
    }
    // the pointer itself has moved all the same: put it back
    case kCGEventMouseMoved: case kCGEventLeftMouseDragged: case kCGEventRightMouseDragged: case kCGEventOtherMouseDragged:
      CGWarpMouseCursorPosition(at);
      return nullptr;
    default: return nullptr;
  }
}

CGImageRef picture(int w,int h) {
  std::vector<uint32_t> px((size_t)w*h);
  lock_draw(px.data(),w,h,w,words);
  CGColorSpaceRef cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c=CGBitmapContextCreate(px.data(),(size_t)w,(size_t)h,8,(size_t)w*4,cs,kCGImageAlphaNoneSkipFirst|kCGBitmapByteOrder32Little);
  CGColorSpaceRelease(cs);
  CGImageRef i=c?CGBitmapContextCreateImage(c):nullptr;
  if (c) CGContextRelease(c);
  return i;
}
void cover() {
  // told also when only the menu bar came or went
  bool same=covers.count==NSScreen.screens.count;
  for (NSUInteger i=0;same&&i<covers.count;i++) same=NSEqualRects(covers[i].frame,NSScreen.screens[i].frame);
  if (same) return;
  NSMutableArray<NSWindow*>* old=covers;
  covers=[NSMutableArray new];
  for (NSScreen* s in NSScreen.screens) {
    NSWindow* w=[[NSWindow alloc] initWithContentRect:s.frame styleMask:NSWindowStyleMaskBorderless
      backing:NSBackingStoreBuffered defer:NO];
    w.releasedWhenClosed=NO;
    w.level=CGShieldingWindowLevel();        // where the system puts its own covers
    w.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorStationary|
      NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorIgnoresCycle;
    w.hidesOnDeactivate=NO;
    w.animationBehavior=NSWindowAnimationBehaviorNone;
    w.sharingType=NSWindowSharingNone;       // newer systems ignore it; the capture leaves it out itself
    w.ignoresMouseEvents=teacher;
    w.contentView.wantsLayer=YES;
    const CGFloat z=s.backingScaleFactor;
    CGImageRef i=picture((int)(s.frame.size.width*z),(int)(s.frame.size.height*z));
    w.contentView.layer.contents=(__bridge id)i;
    if (i) CGImageRelease(i);
    [w setFrame:s.frame display:YES];
    [w orderFrontRegardless];
    [covers addObject:w];
  }
  for (NSWindow* w in old) [w orderOut:nil];
}
// back to the student's program. newer systems only let the active one give that away
void hand_over() {
  if (!before||before.terminated) {[NSApp deactivate]; return;}
  if (@available(macOS 14.0,*)) {
    [NSApp yieldActivationToApplication:before];
    [before activateFromApplication:NSRunningApplication.currentApplication options:0];
  } else [before activateWithOptions:NSApplicationActivateIgnoringOtherApps];
}
// in front the system's own shortcuts and gestures can be turned off (the app switcher,
// mission control, the dock, force quit)
void front() {
  for (NSWindow* w in covers) w.ignoresMouseEvents=teacher;
  if (teacher) {
    NSApp.presentationOptions=NSApplicationPresentationDefault;
    [NSCursor unhide];
    hand_over();
    return;
  }
  [NSApp activateIgnoringOtherApps:YES];
  @try {
    NSApp.presentationOptions=NSApplicationPresentationHideDock|NSApplicationPresentationHideMenuBar|
      NSApplicationPresentationDisableProcessSwitching|NSApplicationPresentationDisableForceQuit|
      NSApplicationPresentationDisableSessionTermination|NSApplicationPresentationDisableHideApplication|
      NSApplicationPresentationDisableAppleMenu;
  } @catch (NSException*) {}
}
void set_teacher(bool on) {
  if (on==teacher) return;
  teacher=on;
  if (!on) [NSCursor hide];
  front();
}
[[noreturn]] void end() {
  NSApp.presentationOptions=NSApplicationPresentationDefault;
  if (!teacher) hand_over();
  _exit(0);                                  // the windows and the tap go with it
}
}

bool lock_has_text() {return true;}
bool lock_text(const std::string& text,int w,int h,int size,uint8_t* a) {
  @autoreleasepool {
    NSString* s=[[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
    CGColorSpaceRef cs=CGColorSpaceCreateDeviceGray();
    CGContextRef c=CGBitmapContextCreate(a,(size_t)w,(size_t)h,8,(size_t)w,cs,(CGBitmapInfo)kCGImageAlphaNone);
    CGColorSpaceRelease(cs);
    if (!s||!c) {if (c) CGContextRelease(c); return true;}
    NSMutableParagraphStyle* p=[NSMutableParagraphStyle new];
    p.alignment=NSTextAlignmentCenter;
    NSDictionary* how=@{NSFontAttributeName:[NSFont systemFontOfSize:size],NSForegroundColorAttributeName:NSColor.whiteColor,NSParagraphStyleAttributeName:p};
    const NSStringDrawingOptions o=NSStringDrawingUsesLineFragmentOrigin|NSStringDrawingUsesFontLeading;
    const CGFloat need=ceil([s boundingRectWithSize:NSMakeSize(w,CGFLOAT_MAX) options:o attributes:how context:nil].size.height);
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithCGContext:c flipped:NO];
    [s drawWithRect:NSMakeRect(0,h-need,w,need) options:o attributes:how context:nil];
    [NSGraphicsContext restoreGraphicsState];
    CGContextRelease(c);
    return need<=h;
  }
}

int lock_main(const std::string& text) {
  words=text;
  @autoreleasepool {
    if (!AXIsProcessTrusted()) {
      answer("no macOS has not allowed it yet: turn on Accessibility for the app that runs the agent (System Settings > Privacy & Security)");
      return 1;
    }
    before=NSWorkspace.sharedWorkspace.frontmostApplication;
    [NSApplication sharedApplication];
    NSApp.activationPolicy=NSApplicationActivationPolicyAccessory;   // not in the dock
    if (CGEventRef e=CGEventCreate(nullptr)) {at=CGEventGetLocation(e); CFRelease(e);}
    held=CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState)&MODS;
    tap=CGEventTapCreate(kCGHIDEventTap,kCGHeadInsertEventTap,kCGEventTapOptionDefault,kCGEventMaskForAllEvents,on_event,nullptr);
    if (!tap) {answer("no macOS does not let this program block the mouse and keyboard"); return 1;}
    CFRunLoopSourceRef src=CFMachPortCreateRunLoopSource(nullptr,tap,0);
    CFRunLoopAddSource(CFRunLoopGetMain(),src,kCFRunLoopCommonModes);
    CFRelease(src);
    cover();
    [NSCursor hide];
    front();
    [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil
      queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*){cover();}];
    // something else may have come to the front
    [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer*) {
      if (!CGEventTapIsEnabled(tap)) CGEventTapEnable(tap,true);
      if (!teacher&&!NSApp.active) front();
    }];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
      std::string line;
      char b[256];
      for (ssize_t n;(n=read(0,b,sizeof b))>0;)
        for (ssize_t i=0;i<n;i++) {
          if (b[i]!='\n') {line+=b[i]; continue;}
          const bool on=line=="teacher 1";
          line.clear();
          dispatch_async(dispatch_get_main_queue(),^{set_teacher(on);});
        }
      dispatch_async(dispatch_get_main_queue(),^{end();});           // the agent closed it, or is gone
      sleep(2);
      _exit(0);                              // even if the window part hangs
    });
    dispatch_async(dispatch_get_main_queue(),^{answer("ok");});
    [NSApp run];
  }
  return 0;
}
