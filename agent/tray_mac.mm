// the icon in the menu bar on macos: a second start of this program (child_mac.hpp)
#import <AppKit/AppKit.h>
#include "tray.hpp"
#include "child_mac.hpp"
#include <mutex>

static NSImage* art(int pt,bool news) {
  NSImage* im=[[NSImage alloc] initWithSize:NSMakeSize(pt,pt)];
  for (int k=1;k<=2;k++) {                   // k 2: for retina screens
    const int n=pt*k;
    const auto v=tray_art(n,news);
    NSBitmapImageRep* r=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:n pixelsHigh:n bitsPerSample:8 samplesPerPixel:4
      hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bitmapFormat:NSBitmapFormatAlphaNonpremultiplied bytesPerRow:n*4 bitsPerPixel:32];
    for (int i=0;i<n*n;i++) {
      unsigned char* p=r.bitmapData+i*4;
      p[0]=v[i]>>16; p[1]=v[i]>>8; p[2]=v[i]; p[3]=v[i]>>24;
    }
    r.size=NSMakeSize(pt,pt);
    [im addRepresentation:r];
  }
  return im;
}
void mac_icon(const std::string&file) {
  @autoreleasepool {
    NSString* f=[NSString stringWithUTF8String:file.c_str()];
    if (f) [NSWorkspace.sharedWorkspace setIcon:art(256,false) forFile:f options:0];
  }
}
void tray(const std::string&url,bool news) {
  static std::mutex mu;
  static child_window c("--tray-window");
  static std::string was;
  std::lock_guard<std::mutex> l(mu);
  const std::string line=url.empty()?"":(news?"1":"0")+url;
  if (line==was) return;
  was=line;
  if (line.empty()) c.stop(); else c.say(line);
}

@interface CIAsk : NSObject
@property(strong) NSURL* url;
- (void)open;
@end
@implementation CIAsk
- (void)open {if (self.url) [NSWorkspace.sharedWorkspace openURL:self.url];}
@end
int tray_main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    NSApp.activationPolicy=NSApplicationActivationPolicyAccessory;      // not in the dock
    CIAsk* ask=[CIAsk new];
    NSStatusItem* it=[NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    it.button.target=ask; it.button.action=@selector(open);
    child_lines(^(NSString* l) {
      if (l.length<2) return;
      const bool news=[l characterAtIndex:0]=='1';
      ask.url=[NSURL URLWithString:[l substringFromIndex:1]];
      it.button.image=art(18,news);
      it.button.toolTip=news?@"สอบถามคุณครู: มีคำตอบใหม่\nAsk the teacher: new reply":@"สอบถามคุณครู\nAsk the teacher";
      it.button.accessibilityLabel=it.button.toolTip;
    });
    [NSApp run];
  }
  return 0;
}
