#include "comply.hpp"
#include "common/keys.hpp"
#include <algorithm>
#include <fstream>
namespace fs=std::filesystem;
using json=nlohmann::json;

void comply::open(const fs::path&file) {
  std::lock_guard<std::mutex> l(mu_);
  file_=file; v_.clear();
  std::ifstream f(file,std::ios::binary); const json j=f?json::parse(f,nullptr,false):json();
  if (j.is_array()) for (auto&x:j) try {v_.push_back({x.at("id"),x.at("name"),x.at("match"),x.at("min"),x.at("os"),x.at("group")});} catch (const json::exception&) {}
}
bool comply::save() {
  json a=json::array(); for (auto&r:v_) a.push_back({{"id",r.id},{"name",r.name},{"match",r.match},{"min",r.min},{"os",r.os},{"group",r.group}});
  fs::path tmp=file_; tmp+=".tmp";
  {std::ofstream f(tmp,std::ios::binary|std::ios::trunc); f<<a.dump(1,' ',false,json::error_handler_t::replace); if (!f.flush()) return false;}
  std::error_code e; fs::rename(tmp,file_,e); return !e;
}
std::vector<comply::rule> comply::list() const {std::lock_guard<std::mutex> l(mu_); return v_;}
std::string comply::set(rule&r) {
  if (r.name.empty()||r.name.size()>120) return "no name";
  if (r.match.empty()) r.match=r.name;
  if (r.match.size()>200) return "too long";
  if (!r.min.empty()&&r.min!="latest"&&(r.min.size()>60||!has_number(r.min))) return "bad version";
  if (!r.os.empty()&&r.os!="windows"&&r.os!="linux"&&r.os!="macos") return "bad system";
  std::lock_guard<std::mutex> l(mu_);
  auto i=std::find_if(v_.begin(),v_.end(),[&](const rule&x){return x.id==r.id;});
  if (r.id.empty()) {if (v_.size()>=MOST) return "too many"; r.id=rand_hex(8); v_.push_back(r);}
  else if (i==v_.end()) return "unknown";
  else *i=r;
  return save()?"":"disk";
}
bool comply::drop(const std::string&id,std::string&name) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto i=v_.begin();i!=v_.end();++i) if (i->id==id) {name=i->name; v_.erase(i); save(); return true;}
  return false;
}
bool comply::has_number(const std::string&v) {return v.find_first_of("0123456789")!=std::string::npos;}
static std::vector<std::string> parts(std::string v) {
  if (const size_t c=v.find(':');c!=std::string::npos&&c<4) v=v.substr(c+1);      // the epoch of a linux package
  std::vector<std::string> r; std::string d;
  for (size_t i=0;i<=v.size();i++) {
    const char c=i<v.size()?v[i]:' ';
    if (c>='0'&&c<='9') {d+=c; continue;}
    if (!d.empty()) {d.erase(0,std::min(d.find_first_not_of('0'),d.size()-1)); r.push_back(d); d.clear();}
    if (c=='-'||c=='+'||c=='~'||(c==' '&&!r.empty())) break;                      // the packager's own number does not count
  }
  while (r.size()>1&&r.back()=="0") r.pop_back();
  return r;
}
int comply::cmp(const std::string&a,const std::string&b) {
  const auto x=parts(a),y=parts(b);
  for (size_t i=0;i<std::max(x.size(),y.size());i++) {
    const std::string p=i<x.size()?x[i]:"0",q=i<y.size()?y[i]:"0";
    if (p.size()!=q.size()) return p.size()<q.size()?-1:1;                         // of any length: no overflow
    if (const int c=p.compare(q)) return c;
  }
  return 0;
}
