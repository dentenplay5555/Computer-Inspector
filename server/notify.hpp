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
#include <set>
#include <string>
#include <thread>
#include <vector>
// tells people outside the dashboard what went wrong and when it is over (README "Notifications"): telegram, discord,
// email, webhooks. notify.json holds the channels with their secrets (owner only; never sent back), notify-state.json
// what is open and waiting. its own lock
class notifier {
public:
  static constexpr size_t MOST=20,LOG=200;
  struct event {std::string key,kind,title,text; std::vector<std::string> pcs; int64_t at=0;};     // key: one open one for each
  struct chan {
    std::string id,name,kind,lang="th"; bool on=true,over=true,wake=true; int least=2,remind=0;     // least: 1 info, 2 warning, 3 critical. over: tell the end too. wake: critical ones in quiet hours too. remind: minutes, 0 never
    int from=-1,to=-1;                                      // quiet hours, minutes of the day; -1 none
    std::map<std::string,std::string> set;                 // telegram token chat, discord url, email host port tls user pass from to fp, webhook url secret
  };
  struct sent {bool ok=false,again=false; std::string why,fp; int after=0;};      // again: worth another try. after: seconds the other side asked for
  ~notifier();
  void open(const std::filesystem::path&dir);
  void raise(const event&e);                               // the same key again: nothing new
  void clear(const std::string&key,int64_t now);
  void taken(const std::string&key);                       // somebody takes care of it: no more reminders
  std::string set(chan c,bool keep,std::string&id);        // keep: secrets that are empty stay as they were. "" or what is wrong
  bool drop(const std::string&id,std::string&name);
  bool level(const std::string&kind,int l);
  bool test(const std::string&id,sent&r,int64_t now);      // at once, waits for it. false: unknown
  nlohmann::json list() const;                             // without secrets
  void tick(int64_t now);
  void flush();
  static bool secret(const std::string&k) {return k=="token"||k=="pass"||k=="secret"||k=="url";}
private:
  struct msg {std::string key,what; event e; int lvl=2; int64_t due=0,since=0;};  // what: new, again, over
  struct line {std::deque<msg> q; int tries=0; int64_t next=0; bool busy=false; std::string why; int64_t ok=0;};     // of one channel
  struct live {event e; int lvl=2; bool taken=false; std::map<std::string,int64_t> told;};     // told: channel -> when last
  struct note {int64_t at=0; std::string chan,title,why; int n=1; bool ok=false;};
  static sent send(const chan&c,const std::vector<msg>&v,int64_t now);
  static std::string words(const chan&c,const std::vector<msg>&v,std::string&title);
  static int64_t quiet_end(const chan&c,int64_t now);       // 0: not quiet now
  int level_of(const std::string&k) const;
  void put(const chan&c,msg m,int64_t now); void work(); bool save_defs(); void save_state();
  void wrote(const std::string&c,const std::string&t,int n,const sent&s,int64_t now);
  mutable std::mutex mu_; std::condition_variable cv_; std::filesystem::path dir_;
  std::map<std::string,chan> ch_; std::map<std::string,int> lvl_; std::map<std::string,line> li_; std::map<std::string,live> on_;
  std::deque<note> log_; std::thread th_; bool end_=false,dirty_=false;
};
