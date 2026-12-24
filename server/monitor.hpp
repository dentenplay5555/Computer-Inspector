#pragma once
#include "outnet.hpp"
#include "agent/json.hpp"
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
// services outside the classroom that this server looks at now and then (README "External services"): only the ones
// that somebody wrote down, one address and one port each. monitors.json, monitors-past.json. its own lock
class monitor {
public:
  static constexpr size_t MOST=100;
  struct def {
    std::string id,name,kind,target,group,want,server;     // kind: web, tcp, dns, ping. want: text on the page, or an address. server: for dns
    int port=0,every=300; bool own=false,on=true;          // every: seconds. own: any certificate will do
  };
  struct event {def d; bool up=false; std::string why; int64_t since=0;};       // up: works again, since: it was away from then on
  using check=std::function<outnet::ans(const def&)>;
  ~monitor();
  void open(const std::filesystem::path&dir,check c=look);
  std::string set(def d,std::string&id);                   // d.id "": a new one. "" or what is wrong
  bool drop(const std::string&id,std::string&name);
  bool now(const std::string&id);                          // look at once
  nlohmann::json list(int64_t now) const;                  // {items:[...],score}
  nlohmann::json one(const std::string&id,int64_t now) const;      // with its past, for the graphs. null: unknown
  std::vector<event> tick(int64_t now);                    // starts what is due; what changed since the last call
  void flush(int64_t now,bool force=false);
  static outnet::ans look(const def&d);
private:
  struct span {int64_t t=0,sum=0; int ok=0,n=0,top=0;};    // t: its start. ok of n worked; ms of those
  struct item {
    def d; int st=0,fails=0,ms=0; int64_t at=0,next=0,since=0; std::string why; bool busy=false;       // st: 0 not known yet, 1 up, 2 down
    std::deque<std::pair<int64_t,int>> raw; std::deque<span> half,day;     // raw: -1 did not work
    std::deque<std::array<int64_t,2>> gone; std::deque<std::string> gwhy;  // when it was away: from, to (0: still)
  };
  static nlohmann::json say(const item&i,int64_t now);
  static double part(const std::deque<span>&v,int64_t from);              // share that worked, 0-1; -1: nothing known
  static int score(const item&i,int64_t now);
  void done(const std::string&id,const def&d,const outnet::ans&a);
  void save_defs(); void work();
  mutable std::mutex mu_; std::condition_variable cv_;
  std::filesystem::path dir_; check check_; std::map<std::string,item> v_;
  std::deque<std::string> q_; std::vector<std::thread> th_; std::vector<event> ev_; bool end_=false,dirty_=false; int64_t saved_=0;
};
