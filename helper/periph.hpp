#pragma once
#include "agent/json.hpp"
// cameras, microphones and usb storage for the whole pc (README "Sound and devices"): what a student without an
// administrator's password cannot undo. true: allowed. windows: privacy settings and policies; linux: kernel modules;
// macos allows this only to device management. what was there before is kept and comes back
// {cam:{on,why}, mic:{on,why}, usb:{on,why}}; why: "" or why it is not so. "note" on usb: from when on
nlohmann::json periph_apply(bool cam,bool mic,bool usb);
