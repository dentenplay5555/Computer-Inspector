// focus mode on macos: other apps are hidden, as with cmd+h. needs no permission
#include "focus.hpp"
#import <AppKit/AppKit.h>
#include <cstdlib>

std::string focus_cannot() {return "";}
void focus_left() {}
std::vector<fwin> focus_windows() {
  std::vector<fwin> v; std::set<int> pids;
  @autoreleasepool {
    NSArray*a=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly|kCGWindowListExcludeDesktopElements,kCGNullWindowID));
    for (NSDictionary*w in a) {
      if ([w[(id)kCGWindowLayer] intValue]!=0) continue;   // menus, the dock, notices
      pids.insert([w[(id)kCGWindowOwnerPID] intValue]);
    }
    for (int pid:pids) {
      NSRunningApplication*r=[NSRunningApplication runningApplicationWithProcessIdentifier:pid];
      if (r&&r.activationPolicy==NSApplicationActivationPolicyRegular) v.push_back({std::to_string(pid),proc_of(pid)});
    }
  }
  return v;
}
void focus_hide(const fwin&w) {@autoreleasepool {[[NSRunningApplication runningApplicationWithProcessIdentifier:std::atoi(w.id.c_str())] hide];}}
void focus_show(const fwin&w) {@autoreleasepool {[[NSRunningApplication runningApplicationWithProcessIdentifier:std::atoi(w.id.c_str())] unhide];}}
