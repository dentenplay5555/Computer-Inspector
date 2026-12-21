#pragma once
#include "block.hpp"
#include <string>
#include <vector>
// starts and quits programs for an administrator (README "Programs"). launch_win.cpp,
// launch_posix.cpp; quit_mac.mm asks an app on macos

struct inst_app {std::string name,key;};     // key: what launch_app takes; only this computer can read it
// the programs in the start menu, /Applications or the .desktop files
std::vector<inst_app> installed_apps();
// "" or why not. key must be in installed_apps() right now, so nothing else can be started;
// name is set to that program's. runs as the student, at most 3 s. waits: not started after that,
// it may be slow or want an administrator's password
std::string launch_app(const std::string&key,std::string&name,bool&waits);
// a bookmark (README "Bookmarks"): kind "app" (a program by its name, whole or a part), "site" (http, https)
// or "cmd" (a line for the shell). name: the program that was started; say: what a command printed, its end.
// waits: a command that still runs after 2.5 s; it goes on
struct mark_done {std::string why,name,say; bool waits=false; int code=0;};
mark_done run_mark(const std::string&kind,const std::string&what);
// the system's part: a line for the shell, without a window of its own
mark_done run_line(const std::string&line);
// a page of this computer in the student's browser. returns at once; false: not with these rights
bool open_url(const std::string&url);
// name as in open_apps(). asks it to close, so it can still ask about unsaved work; force: ends it.
// returns at once: app_open says whether it worked
std::string quit_app(const std::string&name,bool force);
bool app_open(const std::string&name);
// the system's part: asks these to close; "" or why not
std::string ask_close(const std::vector<proc>&v);
#ifdef _WIN32
bool elevated();                             // this agent runs as administrator
#endif
#ifdef __APPLE__
bool mac_quit(int pid);                      // false: not an app that can be asked
#endif
