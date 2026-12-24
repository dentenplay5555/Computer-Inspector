#pragma once
// the services of this pc (README "Services"). service_win.cpp, service_posix.cpp.
// linux: systemd; macos: what is in /Library/LaunchDaemons. without full rights: the user's own
#include <string>
#include <vector>

struct service {
  std::string id,name;                       // "Spooler", "Print Spooler"
  std::string state;                         // "on", "off", "busy" (starting or stopping), "failed"
  std::string start;                         // "auto", "manual", "off"; "": has no such setting
  bool keep=false;                           // the pc or the way to it would be gone: not to be stopped
};
std::vector<service> service_list(std::string&why);
// what: "start", "stop", "restart", or how it starts: "auto", "manual", "off". "" or why not.
// waits until it is done, at most 25 s
std::string service_do(const std::string&id,const std::string&what);
