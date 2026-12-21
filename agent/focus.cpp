#include "focus.hpp"
#include "desk.hpp"
#include "common/apps.hpp"
#include "common/exedir.hpp"
#include "common/sites.hpp"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <iostream>

static int64_t mono_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
static std::string join(const std::vector<std::string>&v) {
  std::string s;
  for (size_t i=0;i<v.size()&&i<12;i++) s+=(i?", ":"")+v[i];
  return v.size()>12?s+", ...":s;
}
void Focus::start() {
  if (focus_cannot().empty()) focus_left();
  th_=std::thread([this]{run();});
}
void Focus::stop() {
  {std::lock_guard<std::mutex> l(mu_); end_=true;}
  cv_.notify_all();
  if (th_.joinable()) th_.join();
}
bool Focus::on() {std::lock_guard<std::mutex> l(mu_); return r_.on;}
void Focus::set(rules in) {
  rules r; r.on=in.on; r.until=in.on?in.until:0;
  if (r.on) {                                // checked here too, whatever the server sends
    for (auto&a:in.apps) {const std::string n=apps::norm(a),w=apps::bad_rule(n); if ((w.empty()||w=="system")&&r.apps.size()<apps::MAX_AGENT) r.apps.push_back(n);}
    for (auto&s:in.sites) {const std::string n=sites::norm(s); if (sites::bad_rule(n).empty()) r.sites.push_back(n);}
    if (!in.apps.empty()&&r.apps.empty()) return;
  }
  bool was,same;
  {
    std::lock_guard<std::mutex> l(mu_);
    was=r_.on; same=r_.on==r.on&&r_.apps==r.apps&&r_.sites==r.sites;
    r_=r; fresh_=fresh_||!same;
  }
  cv_.notify_all();
  if (same) return;
  std::cout<<(r.on?"Focus mode is on":"Focus mode is over")<<std::endl;
  if (!r.on) {if (was) desk_notify("Computer Inspector","โหมดโฟกัสสิ้นสุดแล้ว สามารถใช้งานเครื่องได้ตามปกติ\nFocus mode has ended. All programs and websites are available again."); return;}
  std::string th="โหมดโฟกัสเริ่มต้นแล้ว สามารถใช้งานได้เฉพาะ ",en="Focus mode has started. You may use only ",what=join(r.apps);
  if (!r.sites.empty()) what+=(what.empty()?"":", ")+join(r.sites);
  char t[16]="";
  if (r.until) {
    const std::time_t at=(std::time_t)(r.until/1000); std::tm m{};
#ifdef _WIN32
    localtime_s(&m,&at);
#else
    localtime_r(&at,&m);
#endif
    std::strftime(t,sizeof t,"%H:%M",&m);
  }
  desk_notify("Computer Inspector",th+what+(*t?std::string(" จนถึงเวลา ")+t:"")+"\n"+en+what+(*t?std::string(" until ")+t:"")+".");
}
void Focus::run() {
  std::unique_lock<std::mutex> l(mu_);
  while (!end_) {
    if (!r_.on) cv_.wait(l,[&]{return end_||fresh_;});
    else cv_.wait_for(l,std::chrono::milliseconds(300),[&]{return end_||fresh_;});
    const bool stop=end_,fresh=fresh_; fresh_=false;
    const rules r=r_;
    l.unlock();
    try {
      if (stop||fresh) restore();            // a new list may allow what is hidden
      if (!stop&&r.on&&!r.apps.empty()) {
        if (fresh) own_=own_procs(proc_list({}));   // the agent and what started it
        scan(r.apps);
      }
    } catch (const std::exception&e) {std::cerr<<"Focus mode: "<<e.what()<<'\n';}
    l.lock();
  }
}
void Focus::restore() {
  // the one hidden first was in front
  for (size_t i=hidden_.size();i--;) focus_show(hidden_[i]);
  hidden_.clear(); tries_.clear(); last_.clear();
}
void Focus::tell(const std::string&app,const std::string&why) {
  const int64_t t=mono_ms(); int64_t&last=last_[apps::norm(app)+(why.empty()?"":"!")];
  if (last&&t-last<60000) return;
  last=t;
  std::cout<<"Focus mode: "<<app<<(why.empty()?" is hidden":" stays: "+why)<<std::endl;
  if (why.empty()) desk_notify("Computer Inspector","แอปนี้ถูกจำกัดสิทธิการเข้าถึงในระหว่างโหมดโฟกัส: "+app+" หน้าต่างถูกซ่อนไว้ชั่วคราว และงานจะไม่สูญหาย\nAccess to this app is restricted during focus mode: "+app+". Its window is hidden and no work is lost.");
  told_(app,why);
}
void Focus::scan(const std::vector<std::string>&rules) {
  std::map<std::string,std::pair<int,std::string>> tries;
  for (auto&w:focus_windows()) {
    const proc&p=w.p;
    std::vector<std::string> names={apps::norm(p.name)};
    for (auto&a:p.also) names.push_back(apps::norm(a));
    if (p.name.empty()||own_.count(p.pid)||p.pid==own_pid()||p.ppid==own_pid()||(p.system&&apps::focus_spares(names[0]))) continue;
    bool ok=false;
    for (auto&r:rules) for (auto&n:names) ok=ok||(!n.empty()&&apps::match(r,n));
    if (ok) continue;
    const auto old=tries_.find(w.id);
    const int n=old==tries_.end()?1:old->second.first+1;
    tries[w.id]={n,p.name};
    focus_hide(w);
    if (std::none_of(hidden_.begin(),hidden_.end(),[&](const fwin&x){return x.id==w.id;})) hidden_.push_back(w);
    // still there after a while: windows does not let us, as it runs as administrator
    if (n==8) tell(p.name,"it cannot be hidden, it may run as administrator");
  }
  // gone since the last look: only now it is sure
  for (auto&[id,t]:tries_) if (t.first<8&&!tries.count(id)) tell(t.second,"");
  tries_=std::move(tries);
}
