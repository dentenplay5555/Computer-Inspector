#include "inventory.hpp"
#include <algorithm>
#include <fstream>
using json=nlohmann::json;
namespace fs=std::filesystem;
static std::string low(std::string s) {for (char&c:s) if (c>='A'&&c<='Z') c=(char)(c+32); return s;}
static std::string cut(const json&j,const char*k,size_t n) {
  if (!j.contains(k)||!j[k].is_string()) return "";
  std::string s=j[k].get<std::string>();
  if (s.size()>n) {while (n&&((unsigned char)s[n]&0xC0)==0x80) n--; s.resize(n);}
  for (char&c:s) if ((unsigned char)c<32) c=' ';
  return s;
}
void inventory::open(const fs::path&file) {
  std::lock_guard<std::mutex> l(mu_);
  file_=file;
  std::ifstream f(file,std::ios::binary); if (!f) return;
  const json j=json::parse(f,nullptr,false);
  if (!j.is_object()) return;
  for (auto&[id,x]:j.items()) if (x.is_object()&&x.contains("hw")&&x["hw"].is_object()&&x.contains("sw")&&x["sw"].is_array()&&x.contains("at")&&x["at"].is_number_integer()) v_[id]={x["at"].get<int64_t>(),x["hw"],x["sw"]};
}
bool inventory::set(const std::string&id,const json&d,int64_t now) {
  if (!d.is_object()||!d.contains("hw")||!d["hw"].is_object()||!d.contains("sw")||!d["sw"].is_array()) return false;
  const json&h=d["hw"]; json hw=json::object();
  for (const char*k:{"maker","model","serial","board","bios","cpu","gpu","os"}) if (const std::string s=cut(h,k,300);!s.empty()) hw[k]=s;
  for (const char*k:{"cores","ram"}) if (h.contains(k)&&h[k].is_number_unsigned()) hw[k]=h[k];
  hw["disks"]=json::array(); hw["macs"]=json::array();
  if (h.contains("disks")&&h["disks"].is_array()) for (auto&x:h["disks"]) if (x.is_object()&&hw["disks"].size()<32) hw["disks"].push_back({{"name",cut(x,"name",120)},{"size",x.contains("size")&&x["size"].is_number_unsigned()?x["size"]:json(0)}});
  if (h.contains("macs")&&h["macs"].is_array()) for (auto&x:h["macs"]) if (x.is_string()&&hw["macs"].size()<16) hw["macs"].push_back(cut({{"x",x}},"x",120));
  json sw=json::array();
  for (auto&x:d["sw"]) if (x.is_object()&&sw.size()<4000) if (const std::string n=cut(x,"name",200);!n.empty()) sw.push_back({{"name",n},{"ver",cut(x,"ver",60)},{"by",cut(x,"by",100)}});
  std::lock_guard<std::mutex> l(mu_);
  v_[id]={now,std::move(hw),std::move(sw)};
  dirty_=true;
  return true;
}
void inventory::save() {
  json j=json::object();
  for (auto&[id,x]:v_) j[id]={{"at",x.at},{"hw",x.hw},{"sw",x.sw}};
  fs::path tmp=file_; tmp+=".tmp";
  {
    std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
    f<<j.dump(-1,' ',false,json::error_handler_t::replace);
    if (!f.flush()) return;
  }
  std::error_code e;
  fs::permissions(tmp,fs::perms::owner_read|fs::perms::owner_write,e);
  fs::rename(tmp,file_,e);                   // whole or not at all
  if (!e) dirty_=false;
}
void inventory::drop(const std::string&id) {std::lock_guard<std::mutex> l(mu_); if (v_.erase(id)) dirty_=true;}
void inventory::flush(int64_t now,bool force) {std::lock_guard<std::mutex> l(mu_); if (dirty_&&!file_.empty()&&(force||now-saved_>=20000)) {save(); saved_=now;}}
std::map<std::string,std::pair<int,std::string>> inventory::has(const std::string&what,const std::vector<std::string>&ids,int(*less)(const std::string&,const std::string&)) const {
  const std::string w=low(what); std::map<std::string,std::pair<int,std::string>> r;
  std::lock_guard<std::mutex> l(mu_);
  for (auto&id:ids) {
    auto&o=r[id]; o={0,""};
    auto i=v_.find(id); if (i==v_.end()) continue;
    o.first=1;
    for (auto&x:i->second.sw) if (low(x["name"].get<std::string>()).find(w)!=std::string::npos) {const std::string v=x["ver"].get<std::string>(); if (o.first==1||less(o.second,v)<0) o.second=v; o.first=2;}
  }
  return r;
}
int64_t inventory::at(const std::string&id) const {std::lock_guard<std::mutex> l(mu_); auto i=v_.find(id); return i==v_.end()?0:i->second.at;}
json inventory::all(const std::set<std::string>&of) const {
  std::lock_guard<std::mutex> l(mu_); json a=json::array();
  for (auto&[id,x]:v_) if (of.count(id)) a.push_back({{"id",id},{"at",x.at},{"n",x.sw.size()},{"hw",x.hw}});
  return a;
}
json inventory::one(const std::string&id) const {
  std::lock_guard<std::mutex> l(mu_); auto i=v_.find(id);
  return i==v_.end()?json():json{{"id",id},{"at",i->second.at},{"hw",i->second.hw},{"sw",i->second.sw}};
}
json inventory::find(const std::string&what,const std::vector<std::string>&ids) const {
  const std::string w=low(what);
  std::map<std::string,json> m; json none=json::array(),unknown=json::array();
  std::lock_guard<std::mutex> l(mu_);
  for (auto&id:ids) {
    auto i=v_.find(id); if (i==v_.end()) {unknown.push_back(id); continue;}
    bool any=false;
    for (auto&x:i->second.sw) {
      const std::string n=x["name"].get<std::string>(); if (low(n).find(w)==std::string::npos) continue;
      any=true;
      if (m.size()<100||m.count(n)) {json&p=m[n]; if (p.is_null()) p=json::array(); p.push_back({{"id",id},{"ver",x["ver"]}});}
    }
    if (!any) none.push_back(id);
  }
  json f=json::array(); for (auto&[n,p]:m) f.push_back({{"name",n},{"pcs",p}});
  return {{"found",f},{"none",none},{"unknown",unknown}};
}
