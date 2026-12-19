// the red "your teacher is viewing" banner on macos. a window needs the program's main thread,
// which the agent uses for its own work, so the banner is this same program started a second
// time (--banner-window). it shows the lines it is sent and ends when the agent does
#import <AppKit/AppKit.h>
#include "desk.hpp"
#include <cerrno>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mutex>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;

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
int to=-1;                                   // the banner program's input, -1: not running
pid_t pid=0;

bool start() {
  uint32_t n=0;
  _NSGetExecutablePath(nullptr,&n);
  std::vector<char> self(n+1,'\0');
  int p[2];
  if (_NSGetExecutablePath(self.data(),&n)!=0||pipe(p)!=0) return false;
  // other programs the agent starts must not keep this end open
  fcntl(p[0],F_SETFD,FD_CLOEXEC); fcntl(p[1],F_SETFD,FD_CLOEXEC);
  fcntl(p[1],F_SETNOSIGPIPE,1);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa,p[0],0);
  posix_spawn_file_actions_addopen(&fa,1,"/dev/null",O_WRONLY,0);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  char arg[]="--banner-window";
  char* av[]={self.data(),arg,nullptr};
  const int rc=posix_spawn(&pid,self.data(),&fa,nullptr,av,environ);
  posix_spawn_file_actions_destroy(&fa);
  close(p[0]);
  if (rc!=0) {close(p[1]); return false;}
  to=p[1];
  return true;
}
void stop() {
  if (to<0) return;
  close(to);
  to=-1;
  int st=0;
  waitpid(pid,&st,0);
}
bool say(const std::string& line) {
  for (size_t i=0;i<line.size();) {
    const ssize_t n=write(to,line.data()+i,line.size()-i);
    if (n<0&&errno==EINTR) continue;
    if (n<=0) return false;
    i+=(size_t)n;
  }
  return true;
}
}

void desk_banner(const std::string& text) {
  std::lock_guard<std::mutex> l(mu);
  if (text.empty()) {stop(); return;}
  for (int i=0;i<2;i++) {
    if (to<0&&!start()) break;
    if (say(text+"\n")) return;
    stop();                                  // it was ended by somebody: once more
  }
  desk_notify("Computer Inspector",text);
}

int banner_main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    NSApp.activationPolicy=NSApplicationActivationPolicyAccessory;      // not in the dock
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^{
      std::string line;
      char b[512];
      for (ssize_t n;(n=read(0,b,sizeof b))>0;)
        for (ssize_t i=0;i<n;i++) {
          if (b[i]!='\n') {line+=b[i]; continue;}
          NSString* t=[NSString stringWithUTF8String:line.c_str()];
          line.clear();
          if (t) dispatch_async(dispatch_get_main_queue(),^{show(t);});
        }
      _exit(0);                              // the agent closed it, or is gone
    });
    [NSApp run];
  }
  return 0;
}
