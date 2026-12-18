#pragma once
#include <string>
// what the agent shows on the student's own desktop (desk_posix.cpp, desk_win.cpp)

// a short notice that goes away by itself; returns at once, never throws
void desk_notify(const std::string& title,const std::string& text);
