#pragma once
#include <cstdint>
#include <vector>
// linux only: the agent runs in a wayland session (x11 calls then see nothing useful)
bool on_wayland();
// like grab() in screen.hpp, through the grim program. works on compositors with the
// wlr-screencopy protocol (hyprland, sway, ...), not on gnome or kde
bool grab_wayland(std::vector<uint8_t>& rgb,int& w,int& h);
