#pragma once
#include "json.hpp"
#include <atomic>
#include <functional>
#include <string>
#include <thread>
// sets this windows pc up for the server's website filter (README "Blocked websites"): runs
// setup/web-filter.ps1, which is compiled in, when the server asks for it. needs an agent that
// was started as administrator. webset_win.cpp
// "" if this pc can be started as it is, else why it needs an administrator: it is not set up, and
// without those rights it would look watched while no website is blocked
std::string web_needs_admin(const std::string&host);
class WebSet {
public:
  // said: the answer for the server, from another thread
  WebSet(std::string host,std::string pin,std::string cannot,std::function<void(const nlohmann::json&)> said);
  ~WebSet();
  // {"why": "" or why it cannot, "on": lookups go to this server, "guard": the service is there,
  // "has": guard.exe lies beside the agent}
  nlohmann::json state() const;
  void run(int http_port);                    // returns at once; one at a time
private:
  std::string work(int http_port);            // "" or why not
  std::string host_,pin_,cannot_;             // cannot_: "", or the option that forbids it
  std::function<void(const nlohmann::json&)> said_;
  std::atomic<bool> busy_{false},end_{false};
  std::thread th_;
};
