// the red "your teacher is viewing" banner on macos: a second start of this program (child_mac.hpp)
#import <AppKit/AppKit.h>
#include "desk.hpp"
#include "child_mac.hpp"
#include <mutex>

namespace {
NSPanel* panel=nil;
NSTextField* label=nil;

void show(NSString* text) {
  if (!panel) {
    panel=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,100,30)
      styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    panel.level=NSStatusWindowLevel;         // above normal and full-screen windows, on every space
    panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorStationary|
      NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorIgnoresCycle;
    panel.backgroundColor=[NSColor colorWithSRGBRed:176/255.0 green:32/255.0 blue:32/255.0 alpha:1];
    panel.movableByWindowBackground=YES;     // can be dragged out of the way, but not closed
    panel.hidesOnDeactivate=NO;
    label=[NSTextField labelWithString:@""];
    label.textColor=NSColor.whiteColor;
    label.font=[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
    [panel.contentView addSubview:label];
  }
  const bool first=!panel.visible;
  label.stringValue=text;
  [label sizeToFit];
  const NSSize z=label.frame.size;
  const CGFloat w=z.width+32,h=z.height+12;
  // under the menu bar of the main display; where the student put it once it was there
  const NSRect s=NSScreen.screens.firstObject.visibleFrame,o=panel.frame;
  const CGFloat mid=first?NSMidX(s):NSMidX(o),top=first?NSMaxY(s):NSMaxY(o);
  [panel setFrame:NSMakeRect(mid-w/2,top-h,w,h) display:YES];
  label.frame=NSMakeRect(16,6,z.width,z.height);
  [panel orderFrontRegardless];
}

std::mutex mu;
child_window win("--banner-window");
}

void desk_banner(const std::string& text) {
  std::lock_guard<std::mutex> l(mu);
  if (text.empty()) win.stop();
  else if (!win.say(text)) desk_notify("Computer Inspector",text);
}

int banner_main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    NSApp.activationPolicy=NSApplicationActivationPolicyAccessory;      // not in the dock
    child_lines(^(NSString* t){show(t);});
    [NSApp run];
  }
  return 0;
}
