// asks an app to quit, as cmd+q does: it may still ask about unsaved work
#include "launch.hpp"
#import <AppKit/AppKit.h>

bool mac_quit(int pid) {
  @autoreleasepool {
    NSRunningApplication*a=[NSRunningApplication runningApplicationWithProcessIdentifier:pid];
    return a&&a.activationPolicy!=NSApplicationActivationPolicyProhibited&&[a terminate];
  }
}
