#include "trends.hpp"
#include "history.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
using json=nlohmann::json; namespace fs=std::filesystem;
namespace {
struct tier {int64_t ms; uint32_t n;};
constexpr tier T[3]={{10000,8640},{60000,10080},{300000,25920}};
constexpr uint64_t HEAD=8; const char MAGIC[HEAD+1]="CITREND1";
uint64_t place(int t,int64_t i) {uint64_t o=HEAD; for (int k=0;k<t;k++) o+=(uint64_t)T[k].n*24; return o+(uint64_t)(i%T[t].n)*24;}
}
// percent in hundredths; KB/s on a scale that keeps 0.05 % of any size
uint16_t trends::code(int k,double v) {
  if (!std::isfinite(v)||v<0) v=0;
  return (uint16_t)std::lround(std::min(65535.0,k<3?v*100:std::log2(1+v)*2000));
}
double trends::val(int k,uint16_t c) {const double v=k<3?c/100.0:std::exp2(c/2000.0)-1; return std::round(v*10)/10;}
trends::rec trends::pack(const sum&s) {rec r; r.i=(uint32_t)s.i; for (int k=0;k<NV;k++) {r.a[k]=code(k,s.s[k]/s.n); r.m[k]=code(k,s.m[k]);} return r;}
void trends::add(const std::string&id,const vals&v,int64_t now) {
  if (now<=0||!history::safe_id(id)) return;
  std::lock_guard<std::mutex> l(mu_); auto f=v_.find(id);
  if (f==v_.end()) {if (v_.size()>=MOST) return; f=v_.emplace(id,pc{}).first; f->second.next=now+(int64_t)(std::hash<std::string>{}(id)%60000);}
  pc&p=f->second; p.raw.push_back({now,v}); while (!p.raw.empty()&&(p.raw.front().first<now-3600000||p.raw.size()>4000)) p.raw.pop_front();
  for (int t=0;t<3;t++) {
    sum&s=p.now[t]; const int64_t i=now/T[t].ms;
    if (s.i!=i) {if (s.n&&p.wait[t].size()<1000) p.wait[t].push_back(pack(s)); s=sum(); s.i=i;}
    s.n++; for (int k=0;k<NV;k++) {const double x=std::isfinite(v[k])?std::max(0.0,v[k]):0; s.s[k]+=x; s.m[k]=std::max(s.m[k],x);}
  }
}
void trends::write(const std::string&id,pc&p) {
  bool any=false; for (auto&w:p.wait) any|=!w.empty(); if (!any||dir_.empty()) {if (dir_.empty()) for (auto&w:p.wait) w.clear(); return;}
  std::error_code e; fs::create_directories(dir_,e); const fs::path q=path(id);
  if (!fs::exists(q,e)||fs::file_size(q,e)<HEAD) {std::ofstream n(q,std::ios::binary|std::ios::trunc); n.write(MAGIC,HEAD);}
  std::fstream f(q,std::ios::binary|std::ios::in|std::ios::out);
  for (int t=0;t<3;t++) for (const rec&r:p.wait[t]) {
    // the same span twice: the server was started again within it. the middle of both
    rec o,x=r; f.seekg((std::streamoff)place(t,r.i)); if (!f.read((char*)&o,sizeof o)) {f.clear(); o=rec();}
    if (o.i==r.i) for (int k=0;k<NV;k++) {x.a[k]=(uint16_t)(((int)o.a[k]+r.a[k])/2); x.m[k]=std::max(o.m[k],r.m[k]);}
    f.seekp((std::streamoff)place(t,r.i)); f.write((const char*)&x,sizeof x);
  }
  if (!f.flush()&&!told_) {told_=true; std::cerr<<"Long-term history cannot be written to "<<dir_.string()<<std::endl;}
  for (auto&w:p.wait) w.clear();
}
void trends::flush(int64_t now,bool force) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&[id,p]:v_) {
    if (!force&&p.next>now) continue; p.next=now+60000;
    if (force) for (int t=0;t<3;t++) if (p.now[t].n) {p.wait[t].push_back(pack(p.now[t])); p.now[t]=sum();}
    write(id,p);
  }
}
std::vector<trends::rec> trends::read(const std::string&id,int t) const {
  std::vector<rec> v; if (dir_.empty()) return v; std::ifstream f(path(id),std::ios::binary); char h[HEAD];
  if (!f.read(h,HEAD)||!std::equal(h,h+HEAD,MAGIC)) return v;
  v.resize(T[t].n); f.seekg((std::streamoff)place(t,0)); f.read((char*)v.data(),(std::streamsize)(v.size()*sizeof(rec))); v.resize((size_t)f.gcount()/sizeof(rec));
  return v;
}
void trends::drop(const std::string&id) {std::lock_guard<std::mutex> l(mu_); v_.erase(id); std::error_code e; if (!dir_.empty()&&history::safe_id(id)) fs::remove(path(id),e);}
json trends::get(const std::string&id,const std::string&range,int64_t now) {
  struct how {const char*k; int64_t len; int t; int64_t step;};
  static constexpr how H[]={{"1h",3600000,0,10000},{"24h",86400000,0,120000},{"7d",7*86400000ll,1,900000},{"30d",30*86400000ll,2,3600000},{"90d",90*86400000ll,2,10800000}};
  const how*h=nullptr; for (auto&x:H) if (range==x.k) h=&x; if (!h||!history::safe_id(id)) return nullptr;
  std::lock_guard<std::mutex> l(mu_); const int64_t from=now-h->len; const auto f=v_.find(id);
  struct out {vals s{},m{}; int n=0;}; std::map<int64_t,out> o; json r={{"id",id},{"from",from},{"to",now},{"t",json::array()}}; for (auto n:NAMES) r[n]=json::array();
  const bool fine=h->t==0&&h->len==3600000&&f!=v_.end()&&!f->second.raw.empty();
  const int64_t raw=fine?f->second.raw.front().first:now; int64_t spans=0;      // the last hour as reported, from where there is that
  auto take=[&](const rec&x){
    const int64_t at=(int64_t)x.i*T[h->t].ms; if (!x.i||at<from-T[h->t].ms||at>now||(fine&&at+T[h->t].ms>raw)) return;
    spans++; out&y=o[at/h->step*h->step]; y.n++; for (int k=0;k<NV;k++) {y.s[k]+=val(k,x.a[k]); y.m[k]=std::max(y.m[k],val(k,x.m[k]));}
  };
  for (auto&x:read(id,h->t)) take(x);
  if (f!=v_.end()) {for (auto&x:f->second.wait[h->t]) take(x); if (f->second.now[h->t].n) take(pack(f->second.now[h->t]));}
  auto r1=[](double x){return std::round(x*10)/10;};
  for (auto&[at,y]:o) {r["t"].push_back(at); for (int k=0;k<NV;k++) r[NAMES[k]].push_back({r1(y.s[k]/y.n),y.m[k]});}
  if (fine) for (auto&[at,v]:f->second.raw) {r["t"].push_back(at); for (int k=0;k<NV;k++) r[NAMES[k]].push_back({r1(v[k]),r1(v[k])});}
  if (fine) {int64_t was=-1; for (auto&x:f->second.raw) if (x.first/T[0].ms!=was) {was=x.first/T[0].ms; spans++;}}
  r["step_s"]=fine&&o.empty()?3:h->step/1000; r["on"]=std::min(1.0,std::round(1000.0*(double)spans/(double)(h->len/T[h->t].ms))/1000);
  return r;
}
