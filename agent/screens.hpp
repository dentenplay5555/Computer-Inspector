#pragma once
#include <string>
#include <vector>
// the monitors of this computer, and which one the full-resolution view shows
struct screen_info {
  std::string id;                            // stays the same while it is connected
  int x=0,y=0,w=0,h=0;                       // place on the desktop; w and h in pixels
  bool main=false;
};
// left to right, then top to bottom. empty: cannot tell. (screens_win, _mac, _linux; video_stub)
std::vector<screen_info> list_screens();

void sort_screens(std::vector<screen_info>& v);
void set_monitor(const std::string& name);   // --monitor: the one to begin with, its id or its number from 1
void choose_screen(const std::string& id);   // by the teacher; "" is the one to begin with
// the chosen one if it is still there, else the one to begin with. nullptr only if v is empty
const screen_info* pick_screen(const std::vector<screen_info>& v);
