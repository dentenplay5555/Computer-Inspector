#include "video.hpp"
#include "screens.hpp"
std::unique_ptr<video_source> make_video_source() {return nullptr;}
#ifndef _WIN32                               // there it is in screens_win.cpp
std::vector<screen_info> list_screens() {return {};}
#endif
