#include "lesson.hpp"
#include <algorithm>
#include <fstream>
namespace fs=std::filesystem;
using json=nlohmann::json;

json lessons::say(const lesson&l,bool all) {
  json j={{"id",l.id},{"name",l.name},{"kind",l.kind},{"target",l.target},{"to",l.to},{"by",l.by},{"start",l.start},{"end",l.end},{"ms",l.ms},{"paused",l.paused}};
  if (!all) {
    size_t came=0; int drops=0,hands=0;
    for (auto&[id,p]:l.pcs) {came+=p.first!=0; drops+=p.drops; hands+=p.hands;}
    j["came"]=came; j["of"]=l.pcs.size(); j["drops"]=drops; j["hands"]=hands; j["files"]=l.files.size(); j["polls"]=l.polls.size(); j["works"]=l.works.size(); j["acts"]=l.acts.size()+l.more;
    return j;
  }
  if (l.undo.is_object()) j["undo"]=l.undo;
  j["works"]=l.works; j["more"]=l.more; j["pcs"]=json::object();
  for (auto&[id,p]:l.pcs) j["pcs"][id]={{"first",p.first},{"last",p.last},{"ms",p.ms},{"drops",p.drops},{"hands",p.hands},{"away",p.away}};
  j["files"]=j["polls"]=j["acts"]=json::array();
  for (auto&f:l.files) j["files"].push_back({{"at",f.at},{"pc",f.pc},{"name",f.name},{"size",f.size}});
  for (auto&p:l.polls) j["polls"].push_back({{"at",p.at},{"q",p.q},{"opts",p.opts},{"sums",p.sums}});
  for (auto&a:l.acts) j["acts"].push_back({{"at",a.at},{"by",a.by},{"what",a.what}});
  return j;
}
static lesson from(const json&j) {
  lesson l;
  auto s=[&](const char*k){return j.at(k).get<std::string>();};
  l.id=s("id"); l.name=s("name"); l.kind=s("kind"); l.target=s("target"); l.to=s("to"); l.by=s("by");
  l.start=j.at("start"); l.end=j.at("end"); l.ms=j.at("ms"); l.paused=j.at("paused"); l.more=j.at("more");
  for (auto&[id,p]:j.at("pcs").items()) l.pcs[id]={p.at("first"),p.at("last"),p.at("ms"),p.at("drops"),p.at("hands"),p.at("away").get<std::vector<std::pair<int64_t,int64_t>>>()};
  for (auto&f:j.at("files")) l.files.push_back({f.at("at"),f.at("pc"),f.at("name"),f.at("size")});
  for (auto&p:j.at("polls")) l.polls.push_back({p.at("at"),p.at("q"),p.at("opts").get<std::vector<std::string>>(),p.at("sums").get<std::vector<int>>()});
  for (auto&a:j.at("acts")) l.acts.push_back({a.at("at"),a.at("by"),a.at("what")});
  if (j.contains("works")&&j["works"].is_array()) l.works=j["works"];
  if (j.contains("undo")&&j["undo"].is_object()) l.undo=j["undo"];
  return l;
}
void lessons::undo(const json&u) {std::lock_guard<std::mutex> l(mu_); if (on()) {v_.front().undo=u; save();}}
void lessons::open(const fs::path&file) {
  std::lock_guard<std::mutex> l(mu_);
  file_=file; v_.clear(); was_.clear();
  std::ifstream f(file_,std::ios::binary);
  const json j=f?json::parse(f,nullptr,false):json();
  if (!j.is_array()) return;
  for (auto&x:j) {
    if (v_.size()>=KEEP) break;
    try {
      lesson a=from(x);
      if (!a.end&&!v_.empty()) a.end=a.start+a.ms;       // only the first can still run
      v_.push_back(std::move(a));
    } catch (const json::exception&) {}      // a damaged one is left out
  }
}
void lessons::save() {
  dirty_=false;
  json a=json::array();
  for (auto&l:v_) a.push_back(say(l,true));
  fs::path tmp=file_; tmp+=".tmp";
  {
    std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
    f<<a.dump(-1,' ',false,json::error_handler_t::replace);
    if (!f.flush()) return;
  }
  std::error_code e;
  fs::permissions(tmp,fs::perms::owner_read|fs::perms::owner_write,e);
  fs::rename(tmp,file_,e);                   // whole or not at all
}
std::string lessons::start(lesson n) {
  std::lock_guard<std::mutex> l(mu_);
  if (on()) return "open";
  was_.clear(); last_=0;
  v_.push_front(std::move(n));
  while (v_.size()>KEEP) v_.pop_back();
  save(); return "";
}
std::string lessons::pause(bool p) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on()) return "none";
  if (v_.front().paused!=p) {v_.front().paused=p; was_.clear(); save();}
  return "";
}
bool lessons::end(int64_t now,lesson&o) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on()) return false;
  v_.front().end=now; v_.front().paused=false; o=v_.front(); v_.front().undo=json();
  save(); return true;
}
bool lessons::drop(const std::string&id,std::string&name) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=std::find_if(v_.begin(),v_.end(),[&](const lesson&x){return x.id==id&&x.end;});
  if (i==v_.end()) return false;
  name=i->name; v_.erase(i); save(); return true;
}
bool lessons::running(lesson&o) const {std::lock_guard<std::mutex> l(mu_); if (!on()) return false; o=v_.front(); return true;}
bool lessons::get(const std::string&id,lesson&o) const {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&x:v_) if (x.id==id) {o=x; return true;}
  return false;
}
std::vector<lesson> lessons::list() const {
  std::lock_guard<std::mutex> l(mu_);
  std::vector<lesson> r;
  for (auto&x:v_) if (x.end) r.push_back(x);
  return r;
}
bool lessons::tick(int64_t now,const std::map<std::string,bool>&here) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on()) return false;
  lesson&x=v_.front();
  // not the time the server was off or the computer slept
  const int64_t ms=last_&&now>last_&&now-last_<10000?now-last_:0;
  last_=now;
  if (!x.paused) {
    x.ms+=ms;
    for (auto&[id,up]:here) {
      lesson::pc&p=x.pcs[id];
      const auto w=was_.find(id);
      if (up) {
        if (!p.first) p.first=now;
        p.last=now; p.ms+=ms;
        if (!p.away.empty()&&!p.away.back().second) p.away.back().second=now;
      } else if (w!=was_.end()&&w->second) {
        p.drops++;
        if (p.away.size()<MOST_AWAY) p.away.push_back({now,0});
      }
      was_[id]=up;
    }
  }
  if (now-saved_>(dirty_?5000:60000)) {saved_=now; save();}
  return now-x.start>LONGEST;
}
void lessons::hand(const std::string&pc) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on()) return;
  auto i=v_.front().pcs.find(pc);            // only those of this class
  if (i!=v_.front().pcs.end()) {i->second.hands++; save();}
}
void lessons::file(int64_t now,const std::string&pc,const std::string&name,uint64_t size) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on()||!v_.front().pcs.count(pc)||v_.front().files.size()>=MOST_FILES) return;
  v_.front().files.push_back({now,pc,name,size}); save();
}
void lessons::poll(int64_t now,const std::string&q,const std::vector<std::string>&opts,const std::vector<int>&sums) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on()||v_.front().polls.size()>=100) return;
  v_.front().polls.push_back({now,q,opts,sums}); save();
}
void lessons::works(const json&w) {std::lock_guard<std::mutex> l(mu_); if (on()) {v_.front().works=w; save();}}
void lessons::act(int64_t now,const std::string&by,const std::string&what) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on()) return;
  if (v_.front().acts.size()>=MOST_ACTS) v_.front().more++;
  else v_.front().acts.push_back({now,by,what});
  dirty_=true;
}
