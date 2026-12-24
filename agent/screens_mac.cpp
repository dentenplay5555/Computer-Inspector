#include "screens.hpp"
#include <CoreGraphics/CoreGraphics.h>

std::vector<screen_info> list_screens() {
  std::vector<screen_info> v;
  CGDirectDisplayID id[16];
  uint32_t n=0;
  if (CGGetActiveDisplayList(16,id,&n)!=kCGErrorSuccess) return v;
  for (uint32_t i=0;i<n;i++) {
    if (CGDisplayMirrorsDisplay(id[i])!=kCGNullDirectDisplay) continue;    // shows the same as another one
    CGDisplayModeRef m=CGDisplayCopyDisplayMode(id[i]);
    if (!m) continue;
    const CGRect r=CGDisplayBounds(id[i]);
    // real pixels: a retina screen has more of them than its "looks like" size
    v.push_back({std::to_string(id[i]),(int)r.origin.x,(int)r.origin.y,(int)CGDisplayModeGetPixelWidth(m),
      (int)CGDisplayModeGetPixelHeight(m),id[i]==CGMainDisplayID()});
    CGDisplayModeRelease(m);
  }
  sort_screens(v);
  return v;
}
