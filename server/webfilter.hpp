#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>
// dns server for the classroom (README "Blocked websites"): names that are blocked for the
// computer that asks get this server's own address, everything else is passed on to the real
// dns server and back unchanged. nothing is kept
class webfilter {
public:
  // both are called from the filter's threads, for every lookup. ip: who asks
  std::function<bool(const std::string&ip,const std::string&name)> blocked;
  ~webfilter() {stop();}
  // own: this server's address on the lan. real: the dns server to pass on to ("": the one
  // this computer uses). false and err when port 53 cannot be opened
  bool start(const std::string&own,const std::string&real,std::string&err);
  void stop();
  bool running() const {return run_;}
  std::vector<std::string> upstream() const;   // where lookups are passed on to now
private:
  void udp_loop();
  void tcp_loop();
  void page_loop();
  void tcp_one(intptr_t s,std::string ip);
  std::string refuse(const std::string&q,size_t end,int type,bool gone) const;
  // "" when q is not a lookup to answer. done: the answer is in out, else pass it on
  bool look(const std::string&q,const std::string&ip,std::string&out,bool&done);
  std::string own_,real_;
  bool page_=false;                          // the "blocked" page could be opened on port 80
  intptr_t udp_=-1,tcp_=-1,http_=-1,https_=-1;
  std::atomic<bool> run_{false};
  std::atomic<int> busy_{0};                 // tcp connections being answered
  std::thread a_,b_,c_;
};
// the dns servers this computer uses itself, best first
std::vector<std::string> system_dns();
bool private_ip(const std::string&ip);       // a lan address or this computer
bool is_ip(const std::string&s);
