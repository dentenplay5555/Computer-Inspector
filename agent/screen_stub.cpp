// linux without the x11 headers: wayland sessions still work
#include "screen.hpp"
#include "screen_wayland.hpp"
bool grab(std::vector<uint8_t>& rgb, int& w, int& h) { return on_wayland() && grab_wayland(rgb, w, h); }
