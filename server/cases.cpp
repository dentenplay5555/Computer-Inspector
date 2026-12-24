#include "cases.hpp"
#include "common/keys.hpp"
#include <algorithm>
#include <fstream>
namespace fs=std::filesystem;
using json=nlohmann::json;

json case_json(const cases::item&i,bool all) {
  json j={{"id",i.id},{"kind",i.kind},{"title",i.title},{"text",i.text},{"st",i.st},{"owner",i.owner},{"by",i.by},{"pcs",i.pcs},{"at",i.at},{"upd",i.upd},{"begun",i.begun},{"done",i.done},{"clear",i.clear},{"times",i.times}};
  if (all) {j["evs"]=json::array(); for (auto&e:i.evs) j["evs"].push_back({{"at",e.at},{"by",e.by},{"what",e.what},{"text",e.text}});}
  return j;
}
void cases::open(const fs::path&file) {
  std::lock_guard<std::mutex> l(mu_);
  file_=file; v_.clear();
  std::ifstream f(file_,std::ios::binary);
  const json j=f?json::parse(f,nullptr,false):json();
  if (j.is_array()) for (auto&x:j) try {
    item i; auto s=[&](const char*k){return x.at(k).get<std::string>();};
    i.id=s("id"); i.key=s("key"); i.kind=s("kind"); i.title=s("title"); i.text=s("text"); i.st=s("st"); i.owner=s("owner"); i.by=s("by");
    i.pcs=x.at("pcs").get<std::vector<std::string>>(); i.at=x.at("at"); i.upd=x.at("upd"); i.begun=x.at("begun"); i.done=x.at("done"); i.clear=x.at("clear"); i.times=x.at("times");
    for (auto&e:x.at("evs")) i.evs.push_back({e.at("at"),e.at("by"),e.at("what"),e.at("text")});
    v_.push_back(std::move(i));
  } catch (const json::exception&) {}                      // a damaged one is left out
}
void cases::save() {
  size_t closed=0;
  v_.erase(std::remove_if(v_.begin(),v_.end(),[&](const item&i){return !i.open()&&++closed>KEEP;}),v_.end());
  json a=json::array();
  for (auto&i:v_) {a.push_back(case_json(i,true)); a.back()["key"]=i.key;}
  fs::path tmp=file_; tmp+=".tmp";
  {
    std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
    f<<a.dump(-1,' ',false,json::error_handler_t::replace);
    if (!f.flush()) return;
  }
  std::error_code e;
  fs::permissions(tmp,fs::perms::owner_read|fs::perms::owner_write,e);
  fs::rename(tmp,file_,e);                                 // whole or not at all
}
void cases::say(item&i,int64_t at,const std::string&by,const std::string&what,const std::string&text) {
  if (i.evs.size()>=MOST_EV) i.evs.erase(i.evs.begin()+1); // the first stays: how it began
  i.evs.push_back({at,by,what,text}); i.upd=std::max(at,i.upd+1);
}
std::vector<cases::item> cases::list(bool closed) const {
  std::lock_guard<std::mutex> l(mu_);
  std::vector<item> r;
  for (auto&i:v_) if (i.open()!=closed) r.push_back(i);
  if (!closed) std::reverse(r.begin(),r.end());
  else std::stable_sort(r.begin(),r.end(),[](const item&a,const item&b){return a.done>b.done;});
  return r;
}
bool cases::get(const std::string&id,item&o) const {std::lock_guard<std::mutex> l(mu_); for (auto&i:v_) if (i.id==id) {o=i; return true;} return false;}
bool cases::find(const std::string&key,item&o) const {std::lock_guard<std::mutex> l(mu_); for (auto&i:v_) if (i.open()&&i.key==key) {o=i; return true;} return false;}
std::string cases::add(item&n,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  size_t open=0;
  for (auto&i:v_) if (i.open()) {open++; if (!n.key.empty()&&i.key==n.key) {n=i; return "open";}}
  if (open>=MOST_OPEN) return "full";
  n.id=rand_hex(8); n.st=first_; n.at=now; n.evs.clear(); say(n,now,n.by,first_,n.text);
  v_.push_front(n); save(); return "";
}
void cases::end(item&i,const std::string&st,const std::string&by,const std::string&why,int64_t now) {i.st=st; i.done=now; say(i,now,by,st,why);}
std::string cases::set(const std::string&id,const std::string&by,int64_t upd,const std::string*st,const std::string*owner,const std::string*note,int64_t now,item&o) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=std::find_if(v_.begin(),v_.end(),[&](const item&x){return x.id==id;});
  if (i==v_.end()) return "unknown";
  o=*i;
  if (upd&&i->upd!=upd) return "changed";                  // somebody was faster: nobody goes to the same student twice
  const auto at=[&](const std::string&s){return std::find(states_.begin(),states_.end(),s)-states_.begin();};
  const bool shut=st&&(*st=="done"||*st=="gone");
  if (st&&at(*st)==(ptrdiff_t)states_.size()) return "state";
  if (i->done&&(!st||shut)&&(st||owner)) return "state";   // a closed one can get a note, or be opened again
  if (owner&&*owner!=i->owner) {i->owner=*owner; say(*i,now,by,"owner",*owner);}
  if (note&&!note->empty()&&!shut) say(*i,now,by,"note",*note);
  if (st&&*st!=i->st) {
    if (shut) end(*i,*st,by,note?*note:"",now);
    else {i->st=*st; i->done=0; if (at(*st)>=2&&!i->begun) i->begun=now; say(*i,now,by,*st,"");}
  }
  o=*i; save(); return "";
}
void cases::cause(item n,int64_t now,item&o,bool&fresh) {
  std::lock_guard<std::mutex> l(mu_);
  fresh=false;
  for (auto&i:v_) if (i.key==n.key&&(i.open()||(i.owner.empty()&&i.clear&&now-i.done<24ll*3600*1000&&i.evs.back().by.empty()))) {
    if (i.open()&&!i.clear) {if (i.pcs!=n.pcs) {for (auto&p:n.pcs) if (std::find(i.pcs.begin(),i.pcs.end(),p)==i.pcs.end()) i.pcs.push_back(p);} o=i; return;}
    if (!i.open()) {i.st=first_; i.done=0;}
    i.clear=0; i.times++; i.pcs=n.pcs; say(i,now,"","again",""); o=i; save(); return;
  }
  size_t open=0; for (auto&i:v_) open+=i.open();
  if (open>=MOST_OPEN) return;
  n.id=rand_hex(8); n.st=first_; n.at=now; say(n,now,"",first_,n.text);
  v_.push_front(n); o=n; fresh=true; save();
}
void cases::over(const std::string&key,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&i:v_) if (i.open()&&i.key==key&&!i.clear) {i.clear=now; say(i,now,"","clear",""); save(); return;}
}
std::vector<cases::item> cases::tick(int64_t now,int64_t quiet,int64_t old) {
  std::lock_guard<std::mutex> l(mu_);
  std::vector<item> r;
  for (auto&i:v_) if (i.open()) {
    if (quiet&&i.clear&&i.st==first_&&i.owner.empty()&&now-i.clear>quiet) end(i,"done","","",now);
    else if (old&&now-i.at>old) end(i,"gone","","",now);
    else continue;
    r.push_back(i);
  }
  if (!r.empty()) save();
  return r;
}
