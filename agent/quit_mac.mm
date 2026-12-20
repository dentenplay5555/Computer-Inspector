// asks an app to quit, as cmd+q does: it may still ask about unsaved work
#include "launch.hpp"
#include "trash.hpp"
#import <AppKit/AppKit.h>

bool mac_quit(int pid) {
  @autoreleasepool {
    NSRunningApplication*a=[NSRunningApplication runningApplicationWithProcessIdentifier:pid];
    return a&&a.activationPolicy!=NSApplicationActivationPolicyProhibited&&[a terminate];
  }
}

std::string to_trash(const std::string&path) {
  @autoreleasepool {
    NSError*e=nil;
    if ([NSFileManager.defaultManager trashItemAtURL:[NSURL fileURLWithPath:@(path.c_str())] resultingItemURL:nil error:&e]) return "";
    return e.code==NSFileWriteNoPermissionError?"no permission":"could not be moved to the Trash";
  }
}
