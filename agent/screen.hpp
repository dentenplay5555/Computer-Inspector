#pragma once
#include <cstdint>
#include <vector>
// grabs the whole screen as RGB (3 bytes/pixel, top-down). false if it cannot
bool grab(std::vector<uint8_t>& rgb, int& w, int& h);
