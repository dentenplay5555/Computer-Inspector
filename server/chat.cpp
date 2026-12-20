#include "chat.hpp"
#include "agent/json.hpp"
#include "common/file_proto.hpp"
#include "common/keys.hpp"
#include <algorithm>
#include <fstream>
#include <set>
namespace fs=std::filesystem;
using json=nlohmann::json;

static bool is_id(const std::string&s) {return s.size()==16&&s.find_first_not_of("0123456789abcdef")==std::string::npos;}
void chat::open(const fs::path&dir) {
  std::lock_guard<std::mutex> l(mu_);
  std::error_code e;
  dir_=dir; v_.clear(); up_.clear();
  fs::create_directories(dir_,e);
  fs::permissions(dir_,fs::perms::owner_all,e);
  std::ifstream f(dir_/"log.json",std::ios::binary);
  const json j=f?json::parse(f,nullptr,false):json();
  std::set<std::string> known;
  if (j.is_object()) for (auto&[pc,b]:j.items()) {
    if (!b.is_object()||!b.contains("v")||!b["v"].is_array()) continue;
    box&x=v_[pc];
    auto s=[](const json&m,const char*k){return m.contains(k)&&m[k].is_string()?m[k].get<std::string>():std::string();};
    auto u=[](const json&m,const char*k){return m.contains(k)&&m[k].is_number_unsigned()?m[k].get<uint64_t>():0;};
    x.seen=u(b,"seen");
    for (auto&m:b["v"]) if (m.is_object()) {
      entry a{u(m,"n"),(int64_t)u(m,"at"),s(m,"who"),s(m,"text"),s(m,"f"),s(m,"name"),u(m,"size")};
      if (!a.f.empty()&&!is_id(a.f)) continue;
      n_=std::max(n_,a.n); known.insert(a.f);
      x.v.push_back(a);
    }
  }
  for (auto&x:fs::directory_iterator(dir_,e)) {        // uploads that never ended
    const std::string n=x.path().filename().string(); std::error_code e2;
    if (is_id(n)&&!known.count(n)) fs::remove(x.path(),e2);
  }
}
void chat::save() {
  json j=json::object();
  for (auto&[pc,b]:v_) if (!b.v.empty()) {
    json a=json::array();
    for (auto&x:b.v) {
      a.push_back({{"n",x.n},{"at",(uint64_t)x.at},{"who",x.who}});
      if (x.f.empty()) a.back()["text"]=x.text; else {a.back()["f"]=x.f; a.back()["name"]=x.name; a.back()["size"]=x.size;}
    }
    j[pc]={{"seen",b.seen},{"v",a}};
  }
  const fs::path tmp=dir_/"log.tmp";
  {
    std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
    f<<j.dump(-1,' ',false,json::error_handler_t::replace);
    if (!f.flush()) return;
  }
  std::error_code e;
  fs::permissions(tmp,fs::perms::owner_read|fs::perms::owner_write,e);
  fs::rename(tmp,dir_/"log.json",e);         // whole or not at all
}
void chat::drop(const entry&x) {std::error_code e; if (!x.f.empty()) fs::remove(dir_/x.f,e);}
void chat::trim(box&b,int64_t now) {while (!b.v.empty()&&(b.v.size()>MAX_PC||now-b.v.front().at>KEEP_MS)) {drop(b.v.front()); b.v.pop_front();}}
std::map<std::string,chat::info> chat::sums() const {
  std::lock_guard<std::mutex> l(mu_);
  std::map<std::string,info> m;
  for (auto&[pc,b]:v_) {
    const uint64_t seen=b.seen;
    const size_t f=(size_t)std::count_if(b.v.begin(),b.v.end(),[seen](const entry&x){return x.who.empty()&&x.n>seen;});
    if (!b.v.empty()||b.hand) m[pc]={f,b.v.size(),b.hand};
  }
  return m;
}
std::vector<chat::entry> chat::get(const std::string&pc) const {
  std::lock_guard<std::mutex> l(mu_);
  auto i=v_.find(pc);
  return i==v_.end()?std::vector<entry>():std::vector<entry>(i->second.v.begin(),i->second.v.end());
}
void chat::add(const std::string&pc,const std::string&who,const std::string&text,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  box&b=v_[pc];
  b.v.push_back({++n_,now,who,text,"","",0});
  trim(b,now); save();
}
void chat::seen(const std::string&pc,uint64_t n) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=v_.find(pc);
  if (i==v_.end()||i->second.v.empty()) return;
  n=std::min(n,i->second.v.back().n);
  if (n>i->second.seen) {i->second.seen=n; save();}
}
bool chat::clear(const std::string&pc) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=v_.find(pc);
  if (i==v_.end()||i->second.v.empty()) return false;
  for (auto&x:i->second.v) drop(x);
  i->second.v.clear(); save();
  return true;
}
std::string chat::begin(const std::string&pc,const std::string&name,uint64_t size,int64_t now,std::string&id) {
  std::lock_guard<std::mutex> l(mu_);
  const std::string n=fp::safe_name(name);
  if (n.empty()) return "name";
  if (!size||size>MAX_FILE) return "size";
  uint64_t all=size; std::error_code e;
  for (auto&[p,b]:v_) for (auto&x:b.v) all+=x.size;
  for (auto&[p,u]:up_) if (p!=pc) all+=u.size;
  const auto sp=fs::space(dir_,e);
  if (all>MAX_ALL||e||sp.available<size+512ull*1024*1024) return "disk";
  auto old=up_.find(pc);
  if (old!=up_.end()) {fs::remove(dir_/old->second.id,e); up_.erase(old);}
  id=rand_hex(8);
  if (id.empty()||!std::ofstream(dir_/id,std::ios::binary)) return "disk";
  up_[pc]={id,n,size,0,now};
  return "";
}
std::string chat::piece(const std::string&pc,const std::string&id,uint64_t at,const std::string&d,int64_t now,uint64_t&have,entry&done) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=up_.find(pc);
  have=0;
  if (i==up_.end()||i->second.id!=id) return "unknown";
  upload&u=i->second;
  have=u.have;
  if (at!=u.have) return "at";
  std::error_code e;
  if (d.empty()||d.size()>u.size-u.have) return "size";
  {
    std::ofstream o(dir_/id,std::ios::binary|std::ios::app);
    if (!o.write(d.data(),(std::streamsize)d.size())||!o.flush()) {o.close(); fs::remove(dir_/id,e); up_.erase(i); return "disk";}
  }
  have=u.have+=d.size(); u.last=now;
  if (u.have<u.size) return "";
  done={++n_,now,"","",id,u.name,u.size};
  up_.erase(i);
  box&b=v_[pc]; b.v.push_back(done);
  trim(b,now); save();
  return "";
}
bool chat::read(const std::string&pc,const std::string&id,uint64_t at,size_t most,std::string&d,entry&r) const {
  std::lock_guard<std::mutex> l(mu_);
  auto i=v_.find(pc);
  if (i==v_.end()) return false;
  for (auto&x:i->second.v) if (!x.f.empty()&&x.f==id) {
    if (at>=x.size) return false;
    d.assign((size_t)std::min<uint64_t>(most,x.size-at),'\0');
    std::ifstream f(dir_/id,std::ios::binary);
    r=x;
    return f.seekg((std::streamoff)at)&&f.read(&d[0],(std::streamsize)d.size());
  }
  return false;
}
bool chat::hand(const std::string&pc,bool up,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  if (!up&&!v_.count(pc)) return false;
  box&b=v_[pc];
  if (up==(b.hand!=0)) return false;
  b.hand=up?now:0;
  return true;
}
void chat::lower_all() {std::lock_guard<std::mutex> l(mu_); for (auto&[p,b]:v_) b.hand=0;}
void chat::tick(int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  bool ch=false; std::error_code e;
  for (auto&[p,b]:v_) {const size_t n=b.v.size(); trim(b,now); ch=ch||b.v.size()!=n;}
  for (auto i=up_.begin();i!=up_.end();) if (now-i->second.last>120000) {fs::remove(dir_/i->second.id,e); i=up_.erase(i);} else ++i;
  if (ch) save();
}
