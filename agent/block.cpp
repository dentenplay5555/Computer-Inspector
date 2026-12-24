#include "block.hpp"
#include "desk.hpp"
#include "launch.hpp"
#include "common/apps.hpp"
#include "common/exedir.hpp"
#include <chrono>
#include <iostream>

std::string proc_key(const proc&p) {return std::to_string(p.pid)+"/"+std::to_string(p.ppid)+"/"+p.name;}

std::set<int> own_procs(const std::vector<proc>&all) {
  std::set<int> own;
  std::map<int,int> up;
  for (auto&p:all) up[p.pid]=p.ppid;
  for (int p=own_pid();p>1&&own.insert(p).second;) {auto i=up.find(p); p=i==up.end()?0:i->second;}
  return own;
}

// on windows the agent starts no helpers of its own, but programs it was told to start are its children
static bool helper(const proc&p) {
#ifdef _WIN32
  (void)p; return false;
#else
  return p.ppid==own_pid();
#endif
}
// what goes by this name in open_apps(). why: there is some, but not to be closed
static std::vector<proc> by_name(const std::string&name,std::string&why) {
  const std::vector<proc> all=proc_list({});
  const std::set<int> own=own_procs(all);
  std::vector<proc> v;
  for (auto&p:all) {
    if (p.name!=name) continue;
    if (p.system&&apps::system_name(apps::norm(p.name))) why="it is part of the system";
    else if (own.count(p.pid)||helper(p)) why="the agent runs in it";
    else v.push_back(p);
  }
  return v;
}
mark_done run_mark(const std::string&kind,const std::string&what) {
  mark_done d;
  if (what.empty()||what.size()>1000||what.find('\0')!=std::string::npos) {d.why="bad bookmark"; return d;}
  if (kind=="cmd") return run_line(what);
  if (kind=="site") {
    if (what.rfind("https://",0)!=0&&what.rfind("http://",0)!=0) d.why="bad bookmark";
    else if (!open_url(what)) d.why="the agent runs as administrator, so the program would too";
    return d;
  }
  if (kind!="app") {d.why="unknown"; return d;}
  // the same name is best, then one that starts with it, then one that has it
  const std::string w=apps::norm(what); int best=4; std::string key; size_t len=0;
  for (auto&a:installed_apps()) {
    const std::string n=apps::norm(a.name); const size_t p=n.find(w);
    const int k=n==w?1:p==0?2:p!=std::string::npos?3:4;
    if (k<best||(k==best&&k<4&&n.size()<len)) {best=k; key=a.key; len=n.size();}
  }
  if (best==4) d.why="not installed"; else d.why=launch_app(key,d.name,d.waits);
  return d;
}
std::string quit_app(const std::string&name,bool force) {
  std::string why;
  const std::vector<proc> v=by_name(name,why);
  if (v.empty()) return why;                 // none at all: closed already
  if (!force) return ask_close(v);
  why.clear();
  for (auto&p:v) {const std::string w=proc_end(p,true); if (!w.empty()) why=w;}
  return why;
}
bool app_open(const std::string&name) {std::string why; return !by_name(name,why).empty();}

void Blocker::start() {th_=std::thread([this]{run();});}
void Blocker::stop() {
  {std::lock_guard<std::mutex> l(mu_); end_=true;}
  cv_.notify_all();
  if (th_.joinable()) th_.join();
}
void Blocker::set(const std::vector<std::string>&rules) {
  std::vector<std::string> v;
  for (auto&r:rules) {                       // checked here too, whatever the server sends
    std::string n=apps::norm(r);
    if (apps::bad_rule(n).empty()&&v.size()<apps::MAX_AGENT) v.push_back(n);
  }
  std::lock_guard<std::mutex> l(mu_);
  if (v==rules_) return;
  std::cout<<(v.empty()?std::string("No programs are blocked"):std::to_string(v.size())+" program names are blocked")<<std::endl;
  rules_=std::move(v);
  fresh_=true;
  cv_.notify_all();
}
bool Blocker::on() {std::lock_guard<std::mutex> l(mu_); return !rules_.empty();}

void Blocker::run() {
  std::unique_lock<std::mutex> l(mu_);
  while (!end_) {
    if (rules_.empty()) cv_.wait(l,[&]{return end_||!rules_.empty();});
    else cv_.wait_for(l,std::chrono::seconds(1),[&]{return end_||fresh_;});
    if (end_) return;
    if (fresh_) {fresh_=false; known_.clear();}
    const std::vector<std::string> rules=rules_;
    l.unlock();
    try {scan(rules);} catch (const std::exception&e) {std::cerr<<"Blocking: "<<e.what()<<'\n';}
    l.lock();
  }
}

void Blocker::scan(const std::vector<std::string>&rules) {
  if (rules.empty()) return;
  const std::vector<proc> all=proc_list(known_);
  // never the agent itself, its helpers or what started it (a script in a console)
  const std::set<int> own=own_procs(all);
  const std::string dir=exe_dir();
  std::set<std::string> known,asked;
  for (auto&p:all) {
    const std::string key=proc_key(p);
    if (known_.count(key)) {known.insert(key); continue;}
    std::vector<std::string> names={apps::norm(p.name)};
    for (auto&a:p.also) names.push_back(apps::norm(a));
    bool hit=false;
    std::string shown=p.name;
    for (auto&r:rules) for (size_t i=0;!hit&&i<names.size();i++) {
      hit=!names[i].empty()&&apps::match(r,names[i]);
#ifdef __linux__
      if (hit&&i) shown=p.also[i-1];         // a script, not the bash or python it runs in
#endif
    }
    const bool ours=own.count(p.pid)||helper(p)||(!p.path.empty()&&p.path.rfind(dir,0)==0&&names[0]=="agent");
    if (!hit||ours||(p.system&&apps::system_name(names[0]))) {known.insert(key); continue;}
    const bool again=asked_.count(key)>0;
    asked.insert(key);
    const std::string why=proc_end(p,again);
    int64_t t=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    int64_t&last=last_[apps::norm(shown)+(why.empty()?"":"!")];
    if (last&&t-last<60000) continue;
    last=t;
    std::cout<<"Blocked: "<<shown<<(why.empty()?"":" could not be closed: "+why)<<std::endl;
    if (why.empty()) desk_notify("Computer Inspector","แอปนี้ถูกจำกัดสิทธิการเข้าถึงโดยคุณครู: "+shown+"\nAccess to this app has been restricted by your teacher: "+shown);
    told_(shown,why);
  }
  known_=std::move(known);                   // only what still runs: a pid can be used again
  asked_=std::move(asked);
}
