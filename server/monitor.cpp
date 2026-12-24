#include "monitor.hpp"
#include "common/safe.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <random>
using json=nlohmann::json; namespace fs=std::filesystem;
namespace {
constexpr int64_t HALF=1800000,DAY=86400000; constexpr size_t RAW=360,HALVES=336,DAYS=92,GONE=50;
int64_t clock_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
std::string str(const json&j,const char*k) {return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():"";}
int num(const json&j,const char*k,int d) {return j.contains(k)&&j[k].is_number_integer()?j[k].get<int>():d;}
json out(const monitor::def&d) {return {{"id",d.id},{"name",d.name},{"kind",d.kind},{"target",d.target},{"group",d.group},{"want",d.want},{"server",d.server},{"port",d.port},{"every",d.every},{"own",d.own},{"on",d.on}};}
bool write(const fs::path&p,const json&j) {
  fs::path t=p; t+=".tmp"; {std::ofstream f(t,std::ios::binary|std::ios::trunc); f<<j.dump(-1,' ',false,json::error_handler_t::replace); if (!f.flush()) return false;}
  std::error_code e; fs::rename(t,p,e); return !e;
}
json read(const fs::path&p) {std::ifstream f(p,std::ios::binary); return f?json::parse(f,nullptr,false):json();}
}
outnet::ans monitor::look(const def&d) {
  using namespace outnet; const int W=10000;
  if (d.kind=="tcp") return tcp(d.target,d.port,W);
  if (d.kind=="ping") return ping(d.target,6000);
  if (d.kind=="dns") {
    ans a=dns(d.target,d.server,W);
    if (a.why.empty()&&!d.want.empty()&&(" "+a.body+" ").find(" "+d.want+" ")==std::string::npos) a.why="another address: "+a.body.substr(0,100);
    return a;
  }
  trust t; t.any=d.own;
  ans a=http("GET",d.target,{},"",W,t);
  // one that asks for a login answers
  if (a.why.empty()&&a.st>=400&&a.st!=401&&a.st!=403) a.why="status "+std::to_string(a.st);
  if (a.why.empty()&&!d.want.empty()&&a.body.find(d.want)==std::string::npos) a.why="text not found";
  return a;
}
monitor::~monitor() {{std::lock_guard<std::mutex> l(mu_); end_=true;} cv_.notify_all(); for (auto&t:th_) t.join();}
void monitor::open(const fs::path&dir,check c) {
  std::lock_guard<std::mutex> l(mu_); dir_=dir; check_=std::move(c);
  const json j=read(dir/"monitors.json"),p=read(dir/"monitors-past.json"); int k=0; const int64_t now=clock_ms();
  if (j.is_array()) for (auto&x:j) if (x.is_object()&&v_.size()<MOST) {
    item i; def&d=i.d; d={str(x,"id"),str(x,"name"),str(x,"kind"),str(x,"target"),str(x,"group"),str(x,"want"),str(x,"server"),num(x,"port",0),std::max(60,num(x,"every",300)),x.value("own",false)==true,x.value("on",true)!=false};
    if (d.id.empty()) continue;
    i.next=now+3000+1000*(k++%30);                         // not all of them at once
    if (p.is_object()&&p.contains(d.id)) try {
      const json&q=p[d.id]; i.st=q.at("st"); i.since=q.at("since"); i.why=q.at("why"); i.at=q.at("at"); i.ms=q.at("ms");
      auto spans=[](const json&a,std::deque<span>&o){for (auto&s:a) o.push_back({s.at(0),s.at(1),s.at(2),s.at(3),s.at(4)});};
      for (auto&r:q.at("raw")) i.raw.push_back({r.at(0),r.at(1)});
      spans(q.at("half"),i.half); spans(q.at("day"),i.day);
      for (auto&g:q.at("gone")) {i.gone.push_back({g.at(0).get<int64_t>(),g.at(1).get<int64_t>()}); i.gwhy.push_back(g.at(2));}
    } catch (const json::exception&) {item n; n.d=i.d; n.next=i.next; i=n;}
    v_[d.id]=i;
  }
  for (int i=0;i<4;i++) th_.emplace_back([this]{work();});
}
void monitor::work() {
  std::unique_lock<std::mutex> l(mu_);
  while (true) {
    cv_.wait(l,[&]{return end_||!q_.empty();}); if (end_) return;
    const std::string id=q_.front(); q_.pop_front();
    auto i=v_.find(id); if (i==v_.end()) continue;
    const def d=i->second.d; l.unlock();
    outnet::ans a; a.why="error"; safe("A service check",[&]{a=check_(d);});
    done(id,d,a); l.lock();
  }
}
void monitor::done(const std::string&id,const def&d,const outnet::ans&a) {
  std::lock_guard<std::mutex> l(mu_); auto f=v_.find(id); if (f==v_.end()) return;
  item&i=f->second; i.busy=false; const int64_t now=clock_ms(); const bool ok=a.why.empty();
  if (i.d.target!=d.target||i.d.kind!=d.kind||i.d.port!=d.port) {i.next=now; return;}      // changed while it was looked at
  i.at=now; i.ms=ok?std::max(1,a.ms):0; dirty_=true;
  i.raw.push_back({now,ok?i.ms:-1}); if (i.raw.size()>RAW) i.raw.pop_front();
  auto into=[&](std::deque<span>&v,int64_t len,size_t most){
    const int64_t t=now-now%len; if (v.empty()||v.back().t!=t) {v.push_back({t}); if (v.size()>most) v.pop_front();}
    span&s=v.back(); s.n++; if (ok) {s.ok++; s.sum+=i.ms; s.top=std::max(s.top,i.ms);}
  };
  into(i.half,HALF,HALVES); into(i.day,DAY,DAYS);
  if (ok) {
    if (i.st==2) {ev_.push_back({i.d,true,i.why,i.since}); if (!i.gone.empty()&&!i.gone.back()[1]) i.gone.back()[1]=now;}
    if (i.st!=1) i.since=now;
    i.st=1; i.fails=0; i.why.clear();
  } else {
    i.why=a.why.substr(0,200);
    // one slip is none: looked at again soon before anybody hears of it
    if (++i.fails>=2&&i.st!=2) {
      const int64_t from=i.raw.size()>1?i.raw[i.raw.size()-2].first:now;
      i.st=2; i.since=from; ev_.push_back({i.d,false,i.why,from});
      i.gone.push_back({from,0}); i.gwhy.push_back(i.why); if (i.gone.size()>GONE) {i.gone.pop_front(); i.gwhy.pop_front();}
    }
  }
  i.next=now+(i.fails==1?20000:(int64_t)i.d.every*1000);
}
std::vector<monitor::event> monitor::tick(int64_t now) {
  std::vector<event> e; bool any=false;
  {
    std::lock_guard<std::mutex> l(mu_); e.swap(ev_);
    for (auto&[k,i]:v_) if (i.d.on&&!i.busy&&i.next<=now) {i.busy=any=true; q_.push_back(k);}
  }
  if (any) cv_.notify_all();
  flush(now); return e;
}
bool monitor::now(const std::string&id) {std::lock_guard<std::mutex> l(mu_); auto i=v_.find(id); if (i==v_.end()) return false; i->second.next=0; return true;}
void monitor::save_defs() {json j=json::array(); for (auto&[k,i]:v_) j.push_back(out(i.d)); write(dir_/"monitors.json",j);}
void monitor::flush(int64_t now,bool force) {
  std::lock_guard<std::mutex> l(mu_); if (dir_.empty()||!dirty_||(!force&&now-saved_<300000)) return;
  json j=json::object(); auto spans=[](const std::deque<span>&v){json a=json::array(); for (auto&s:v) a.push_back({s.t,s.sum,s.ok,s.n,s.top}); return a;};
  for (auto&[k,i]:v_) {
    json r=json::array(),g=json::array(); for (auto&[t,m]:i.raw) r.push_back({t,m}); for (size_t n=0;n<i.gone.size();n++) g.push_back({i.gone[n][0],i.gone[n][1],i.gwhy[n]});
    j[k]={{"st",i.st},{"since",i.since},{"why",i.why},{"at",i.at},{"ms",i.ms},{"raw",r},{"half",spans(i.half)},{"day",spans(i.day)},{"gone",g}};
  }
  if (write(dir_/"monitors-past.json",j)) {dirty_=false; saved_=now;}
}
std::string monitor::set(def d,std::string&id) {
  bool tls; std::string h,p; int port;
  if (d.name.empty()||d.name.size()>200) return "name";
  if (d.kind=="web") {if (!outnet::split(d.target,tls,h,port,p)) return "address"; d.port=0;}
  else if (d.kind=="tcp"||d.kind=="ping"||d.kind=="dns") {if (!outnet::host_ok(d.target)) return "address"; if (d.kind!="tcp") d.port=0;}
  else return "kind";
  if (d.kind=="tcp"&&(d.port<1||d.port>65535)) return "port";
  if (d.kind!="dns") d.server.clear(); else if (!d.server.empty()&&!outnet::host_ok(d.server)) return "server";
  if (d.kind!="web") d.own=false; if (d.kind=="tcp"||d.kind=="ping") d.want.clear();
  if (d.want.size()>300||d.group.size()>200) return "too long";
  if (d.every<60||d.every>86400) return "every";
  std::lock_guard<std::mutex> l(mu_);
  if (d.id.empty()) {
    if (v_.size()>=MOST) return "full";
    static std::mt19937_64 r{std::random_device{}()}; do {char b[17]; snprintf(b,sizeof b,"%016llx",(unsigned long long)r()); d.id=std::string(b).substr(0,10);} while (v_.count(d.id));
    v_[d.id].d=d;
  } else {
    auto i=v_.find(d.id); if (i==v_.end()) return "unknown";
    item&x=i->second; const bool other=x.d.kind!=d.kind||x.d.target!=d.target||x.d.port!=d.port;
    if (other||(x.d.on&&!d.on)) {if (x.st==2) {ev_.push_back({x.d,true,x.why,x.since}); if (!x.gone.empty()&&!x.gone.back()[1]) x.gone.back()[1]=clock_ms();} x.st=x.fails=0;}
    if (other) {const bool b=x.busy; x=item(); x.busy=b;}  // another service: its past is not this one's
    x.d=d; x.next=0;
  }
  id=d.id; dirty_=true; save_defs(); return "";
}
bool monitor::drop(const std::string&id,std::string&name) {
  std::lock_guard<std::mutex> l(mu_); auto i=v_.find(id); if (i==v_.end()) return false;
  name=i->second.d.name; if (i->second.st==2) ev_.push_back({i->second.d,true,i->second.why,i->second.since});
  v_.erase(i); dirty_=true; save_defs(); return true;
}
double monitor::part(const std::deque<span>&v,int64_t from) {int64_t ok=0,n=0; for (auto&s:v) if (s.t>=from) {ok+=s.ok; n+=s.n;} return n?(double)ok/(double)n:-1;}
// 0-100: the share of the last 24 hours that worked, less 10 while it is much slower than in the last 7 days, and at most 50 while it is down
int monitor::score(const item&i,int64_t now) {
  const double p=part(i.half,now-DAY-HALF); if (p<0||!i.d.on) return -1;
  double s=100*p; int64_t sum=0,n=0,a=0,k=0;
  for (auto&x:i.half) {sum+=x.sum; n+=x.ok; if (x.t>=now-2*HALF) {a+=x.sum; k+=x.ok;}}
  if (n>20&&k&&(double)a/k>100&&(double)a/k>2.0*sum/n) s-=10;
  if (i.st==2) s=std::min(s,50.0);
  return (int)std::floor(std::max(0.0,s));
}
json monitor::say(const item&i,int64_t now) {
  json j=out(i.d); auto pc=[](double v){return v<0?json():json(std::floor(v*100000)/1000);};
  j["st"]=!i.d.on?"off":i.st==1?i.fails?"again":"up":i.st==2?"down":"wait"; j["ms"]=i.ms; j["at"]=i.at; j["since"]=i.since; j["why"]=i.why;
  j["up"]={{"d1",pc(part(i.half,now-DAY-HALF))},{"d7",pc(part(i.half,now-7*DAY))},{"d30",pc(part(i.day,now-30*DAY))},{"d90",pc(part(i.day,now-90*DAY))}};
  const int s=score(i,now); j["score"]=s<0?json():json(s);
  json m=json::array(); for (size_t k=i.raw.size()>40?i.raw.size()-40:0;k<i.raw.size();k++) m.push_back(i.raw[k].second); j["last"]=m;
  return j;
}
json monitor::list(int64_t now) const {
  std::lock_guard<std::mutex> l(mu_); json a=json::array(); int sum=0,n=0; std::map<std::string,std::pair<int,int>> g;
  for (auto&[k,i]:v_) {a.push_back(say(i,now)); const int s=score(i,now); if (s>=0) {sum+=s; n++; g[i.d.group].first+=s; g[i.d.group].second++;}}
  json gs=json::object(); for (auto&[k,x]:g) gs[k]=x.first/x.second;
  return {{"items",a},{"score",n?json(sum/n):json()},{"groups",gs}};
}
json monitor::one(const std::string&id,int64_t now) const {
  std::lock_guard<std::mutex> l(mu_); auto f=v_.find(id); if (f==v_.end()) return nullptr;
  const item&i=f->second; json j=say(i,now); auto spans=[](const std::deque<span>&v){json a=json::array(); for (auto&s:v) a.push_back({s.t,s.ok?s.sum/s.ok:0,s.ok,s.n,s.top}); return a;};
  json r=json::array(),g=json::array(); for (auto&[t,m]:i.raw) r.push_back({t,m}); for (size_t n=i.gone.size();n-->0;) g.push_back({{"from",i.gone[n][0]},{"to",i.gone[n][1]},{"why",i.gwhy[n]}});
  j["raw"]=r; j["half"]=spans(i.half); j["day"]=spans(i.day); j["gone"]=g; return j;
}
