#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
// dns server for the classroom (README "Blocked websites"): names that are blocked for the
// computer that asks get this server's own address, everything else is passed on to the real
// dns server and back. nothing is written down; the addresses a computer got are remembered for
// two hours, to end its open connections when their website is blocked
class webca;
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
  // the page over https: null to close such connections at once
  void page(std::shared_ptr<webca> c) {std::lock_guard<std::mutex> l(ca_mu_); ca_=std::move(c);}
  // address and name, what that computer got lately. websites share addresses
  std::vector<std::pair<std::string,std::string>> seen(const std::string&ip) const;
  std::vector<std::string> upstream() const;   // where lookups are passed on to now
private:
  void udp_loop();
  void tcp_loop();
  void page_loop();
  void tcp_one(intptr_t s,std::string ip);
  std::string refuse(const std::string&q,size_t end,int type,bool gone) const;
  // "" when q is not a lookup to answer. done: the answer is in out, else pass it on
  bool look(const std::string&q,const std::string&ip,std::string&out,bool&done);
  void note(const std::string&ip,const std::string&q,std::string&r);     // an answer on its way back
  std::string own_,real_;
  mutable std::mutex ca_mu_; std::shared_ptr<webca> ca_;
  mutable std::mutex seen_mu_; std::map<std::string,std::map<std::pair<std::string,std::string>,int64_t>> seen_;   // who -> address, name -> when
  bool page_=false;                          // the "blocked" page could be opened on port 80
  intptr_t udp_=-1,tcp_=-1,http_=-1,https_=-1;
  std::atomic<bool> run_{false};
  std::atomic<int> guests_{0};               // browsers being shown the page
  std::atomic<int> busy_{0};                 // tcp connections being answered
  std::thread a_,b_,c_;
};
// the dns servers this computer uses itself, best first
std::vector<std::string> system_dns();
bool private_ip(const std::string&ip);       // a lan address or this computer
bool is_ip(const std::string&s);
