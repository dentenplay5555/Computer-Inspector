#pragma once
// audit.log, newest first, for the dashboard's timeline (README "Timeline and notifications")
#include <cstdint>
#include <string>
#include <vector>

struct tl_entry {
  std::string time,by,what;                  // "2026-12-20 18:21:23", address or "server"
  std::string cat;                           // pc, login, agent, view, control, block, setup
  std::string ev,pc;                         // cat pc: the kind of event and the computer
};
struct tl_query {
  uint64_t before=0;                         // a place in the file, from next; 0: from the end
  std::string cat,pc,text,day;               // empty: all of them. day: "2026-12-20"
  bool plain=false;                          // for teachers: no logins, agents and settings, no addresses
  size_t most=100;
};
// next: where older ones go on, 0: there are none. it may come with few or no entries, when a
// long stretch of the file had nothing that fits
std::vector<tl_entry> read_timeline(const std::string&file,const tl_query&q,uint64_t&next);
std::string tl_cat(const std::string&what);    // the category of a line that is not an event
bool tl_parse(const std::string&line,tl_entry&e);
