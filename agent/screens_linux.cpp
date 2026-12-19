#include "screens.hpp"
#include "screen_wayland.hpp"
#ifdef HAVE_WAYLAND_FEED
#include "wayland_link.hpp"
#endif
#ifdef HAVE_X11_FEED
#include "x11_monitor.hpp"
#endif

std::vector<screen_info> list_screens() {
  if (on_wayland()) {
#ifdef HAVE_WAYLAND_FEED
    wayland_link l;
    if (l.open()) return l.screens();
#endif
    return {};
  }
#ifdef HAVE_X11_FEED
  x11_quiet();
  if (Display* d=XOpenDisplay(nullptr)) {
    auto v=x11_screens(d);
    XCloseDisplay(d);
    return v;
  }
#endif
  return {};
}
