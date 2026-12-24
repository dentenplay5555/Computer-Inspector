#pragma once
#include "json.hpp"
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
// what the dashboard asks a computer about itself (README "Processes, network and inventory").
// look_win.cpp, look_posix.cpp; every function takes up to some seconds and never throws

// the programs that use the most: [{pid,name,path,start,cpu,ram,rx,tx,conns,hung}]. rx, tx in KB/s and
// hung are left out where the system does not say. measured over about 2 seconds
nlohmann::json look_procs();
// {gateway, pings:[{to,host,sent,got,ms,jitter}], dns:{ok,ms,name}, ifs:[{name,up,kind,ip,mbps}]}
nlohmann::json look_net(const std::string&server);
// {hw:{maker,model,serial,bios,cpu,cores,ram,gpu,os,disks:[{name,size}],macs:[]}, sw:[{name,ver,by}]}
nlohmann::json look_inv();
// where this computer is in the network: {topo, ip, len, mac, kind, mbps, gw, gwmac, gwok, dns:[], ap, ssid, seen:[[ip,mac]]}.
// seen: what the system knows already from its own traffic; nothing is scanned
nlohmann::json look_topo();
nlohmann::json look_ai();          // aiuse.hpp, for the person who is signed in
// {up: s, temp: °C, bat:{per,health,cycles,plug}}; what is not known is left out. quick
nlohmann::json look_health();

// answers one question after the other on its own thread: measuring must not hold up a lock
class Looker {
public:
  explicit Looker(std::function<void(const nlohmann::json&)> say,std::string server):say_(std::move(say)),server_(std::move(server)) {}
  ~Looker();
  void ask(const nlohmann::json&m);          // {type:"look", n, what: "procs", "net", "inv", "topo" or "ai"}
private:
  void run();
  std::function<void(const nlohmann::json&)> say_;
  std::string server_;
  std::mutex mu_; std::condition_variable cv_;
  std::deque<nlohmann::json> q_; bool end_=false;
  std::thread th_;
};
// for both systems: the numbers of one row of pings
nlohmann::json ping_say(const char*to,const std::string&host,int sent,const std::vector<double>&ms);
// the ones that use the most of something, at most 40, from [{...}]
nlohmann::json look_top(nlohmann::json all);
