// the window with the teacher's screen on macos (show_posix.cpp)
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "show.hpp"
#include "../common/show_proto.hpp"
#include <cerrno>
#include <unistd.h>

namespace {
NSString* str(const char*s) {return [NSString stringWithUTF8String:s];}
void tell(char c) {(void)!write(0,&c,1);}
bool take(void*to,size_t n) {
  for (char*p=(char*)to;n;) {
    const ssize_t k=read(0,p,n);
    if (k<0&&errno==EINTR) continue;
    if (k<=0) return false;
    p+=k; n-=(size_t)k;
  }
  return true;
}
}

@interface ShowWindow : NSObject<NSWindowDelegate,NSApplicationDelegate> {
@public NSWindow* win; NSView* view; BOOL asking;
}
@end
@implementation ShowWindow
- (void)ask {
  if (asking) return;
  asking=YES;
  NSAlert* a=[NSAlert new];
  a.messageText=str(SHOW_ASK);
  a.informativeText=str(SHOW_MORE);
  NSButton* keep=[a addButtonWithTitle:str(SHOW_NOT)];
  keep.keyEquivalent=@"\r";
  [a addButtonWithTitle:str(SHOW_YES)];
  [a beginSheetModalForWindow:win completionHandler:^(NSModalResponse r){
    self->asking=NO;
    if (r==NSAlertSecondButtonReturn) {tell(SHOW_CLOSED); _exit(0);}
  }];
}
- (BOOL)windowShouldClose:(NSWindow*)w {(void)w; [self ask]; return NO;}
// "quit" in the dock
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)a {(void)a; [win makeKeyAndOrderFront:nil]; [self ask]; return NSTerminateCancel;}
@end

int show_main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    NSApp.activationPolicy=NSApplicationActivationPolicyRegular;        // in the dock, to find it again
    static ShowWindow* me=[ShowWindow new];
    NSApp.delegate=me;
    const NSRect s=NSScreen.mainScreen.visibleFrame;
    const CGFloat w=s.size.width*0.75,h=s.size.height*0.75;
    me->win=[[NSWindow alloc] initWithContentRect:NSMakeRect(NSMidX(s)-w/2,NSMidY(s)-h/2,w,h)
      styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable
      backing:NSBackingStoreBuffered defer:NO];
    me->win.title=str(SHOW_TITLE);
    me->win.releasedWhenClosed=NO;
    me->win.delegate=me;
    me->win.minSize=NSMakeSize(420,260);
    me->win.backgroundColor=NSColor.blackColor;
    me->win.collectionBehavior=NSWindowCollectionBehaviorFullScreenPrimary;
    me->view=me->win.contentView;
    me->view.wantsLayer=YES;
    me->view.layer.contentsGravity=kCAGravityResizeAspect;
    me->view.layer.minificationFilter=kCAFilterTrilinear;
    [me->win makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
      tell(SHOW_READY);
      for (uint32_t n=0;take(&n,sizeof n)&&n&&n<=shp::MAX_JPG;) {
        @autoreleasepool {
          NSMutableData* d=[NSMutableData dataWithLength:n];
          if (!take(d.mutableBytes,n)) break;
          NSBitmapImageRep* r=[NSBitmapImageRep imageRepWithData:d];
          const bool ok=r&&r.pixelsWide>0&&r.pixelsHigh>0&&r.pixelsWide<=shp::MAX_SIDE&&r.pixelsHigh<=shp::MAX_SIDE&&r.CGImage;
          if (ok) dispatch_sync(dispatch_get_main_queue(),^{
            [CATransaction begin];
            CATransaction.disableActions=YES;
            me->view.layer.contents=(__bridge id)r.CGImage;
            [CATransaction commit];
          });
          tell(ok?SHOW_TAKEN:SHOW_BAD);
        }
      }
      _exit(0);                              // the agent closed it, or is gone
    });
    [NSApp run];
  }
  return 0;
}
