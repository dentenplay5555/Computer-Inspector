#include "topo.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
namespace fs=std::filesystem;
using json=nlohmann::json;
static std::string text(const json&j,const char*k,size_t max=64) {
  if (!j.is_object()||!j.contains(k)||!j[k].is_string()) return "";
  std::string s=j[k].get<std::string>(); if (s.size()>max) return "";
  for (unsigned char c:s) if (c<32) return "";
  return s;
}
static bool ip4(const std::string&s,uint32_t&v) {
  unsigned a,b,c,d; char x; if (sscanf(s.c_str(),"%3u.%3u.%3u.%3u%c",&a,&b,&c,&d,&x)!=4||a>255||b>255||c>255||d>255) return false;
  v=a<<24|b<<16|c<<8|d; return true;
}
static std::string say4(uint32_t v) {return std::to_string(v>>24)+"."+std::to_string(v>>16&255)+"."+std::to_string(v>>8&255)+"."+std::to_string(v&255);}
std::string topo::mac_of(const std::string&s) {
  unsigned v[6]; char x; char b[20];
  if (sscanf(s.c_str(),"%2x%*1[:-]%2x%*1[:-]%2x%*1[:-]%2x%*1[:-]%2x%*1[:-]%2x%c",v,v+1,v+2,v+3,v+4,v+5,&x)!=6) return "";
  if (v[0]==2&&!(v[1]|v[2]|v[3]|v[4]|v[5])) return "";      // what macos says instead of an address
  if (v[0]&1||!(v[0]|v[1]|v[2]|v[3]|v[4]|v[5])) return "";
  snprintf(b,sizeof b,"%02x:%02x:%02x:%02x:%02x:%02x",v[0],v[1],v[2],v[3],v[4],v[5]); return b;
}
void topo::open(const fs::path&file) {
  std::lock_guard<std::mutex> l(mu_); file_=file;
  std::ifstream f(file,std::ios::binary); const json j=f?json::parse(f,nullptr,false):json(); if (!j.is_object()) return;
  if (j.contains("pcs")&&j["pcs"].is_object()) for (auto&[id,x]:j["pcs"].items()) if (x.is_object()&&x.contains("at")&&x["at"].is_number_integer()&&x.contains("d")&&x["d"].is_object()&&x["d"].contains("seen")&&x["d"]["seen"].is_array()) v_[id]={x["d"],x["at"].get<int64_t>()};
  if (j.contains("names")&&j["names"].is_object()) for (auto&[m,x]:j["names"].items()) if (x.is_string()) names_[m]=x.get<std::string>();
  if (j.contains("outs")&&j["outs"].is_array()) for (auto&x:j["outs"]) if (x.is_array()&&x.size()==5&&x[0].is_number_integer()&&x[1].is_string()&&x[2].is_number_integer()&&x[3].is_number_integer()&&x[4].is_boolean()) outs_.push_back({x[0],x[1],x[2],x[3],x[4]});
}
bool topo::set(const std::string&pc,const json&d,int64_t now) {
  uint32_t ip=0,gw=0; const std::string i=text(d,"ip"),g=text(d,"gw"); if (!ip4(i,ip)) return false;
  const int len=d.contains("len")&&d["len"].is_number_integer()?std::clamp(d["len"].get<int>(),0,32):24;
  json x={{"ip",i},{"net",say4(len?ip&(~0u<<(32-len)):0)+"/"+std::to_string(len)},{"gw",ip4(g,gw)?g:""},{"mac",mac_of(text(d,"mac"))},{"gwmac",mac_of(text(d,"gwmac"))},
    {"kind",text(d,"kind")=="wifi"?"wifi":text(d,"kind")=="cable"?"cable":"other"},{"ap",mac_of(text(d,"ap"))},{"ssid",text(d,"ssid",100)},{"gwok",!d.contains("gwok")||d["gwok"]!=false},{"dns",json::array()},{"seen",json::array()}};
  if (d.contains("mbps")&&d["mbps"].is_number_integer()&&d["mbps"]>0&&d["mbps"]<=1000000) x["mbps"]=d["mbps"];
  uint32_t v; std::set<std::string> had;
  if (d.contains("dns")&&d["dns"].is_array()) for (auto&n:d["dns"]) if (n.is_string()&&x["dns"].size()<4&&(ip4(n.get<std::string>(),v)||(n.get<std::string>().size()<50&&n.get<std::string>().find(':')!=std::string::npos))) x["dns"].push_back(n);
  if (d.contains("seen")&&d["seen"].is_array()) for (auto&n:d["seen"]) if (n.is_array()&&n.size()==2&&n[0].is_string()&&n[1].is_string()&&x["seen"].size()<300) {
    const std::string m=mac_of(n[1].get<std::string>()); if (!m.empty()&&ip4(n[0].get<std::string>(),v)&&(!len||(v&(~0u<<(32-len)))==(ip&(~0u<<(32-len))))&&had.insert(n[0].get<std::string>()).second) x["seen"].push_back({n[0],m});
  }
  std::lock_guard<std::mutex> l(mu_); v_[pc]={x,now}; dirty_=true; return true;
}
int64_t topo::at(const std::string&pc) const {std::lock_guard<std::mutex> l(mu_); auto i=v_.find(pc); return i==v_.end()?0:i->second.at;}
void topo::drop(const std::string&pc) {std::lock_guard<std::mutex> l(mu_); if (v_.erase(pc)) dirty_=true;}
bool topo::name(const std::string&mac,const std::string&s) {
  const std::string m=mac_of(mac); if (m.empty()) return false;
  std::lock_guard<std::mutex> l(mu_); if (s.empty()) names_.erase(m); else {if (names_.size()>=2000&&!names_.count(m)) return false; names_[m]=s;} dirty_=true; return true;
}
// two rooms may use the same addresses: the gateway's hardware address tells them apart
std::map<std::string,std::string> topo::keys() const {
  std::map<std::string,std::string> r; std::map<std::string,std::set<std::string>> full;
  const auto base=[](const json&d){return d["net"].get<std::string>()+" "+d["gw"].get<std::string>();};
  for (auto&[id,x]:v_) if (x.d["gwmac"]!="") full[base(x.d)].insert(x.d["gwmac"].get<std::string>());
  for (auto&[id,x]:v_) {std::string m=x.d["gwmac"].get<std::string>(); const std::string b=base(x.d); if (m.empty()&&full[b].size()==1) m=*full[b].begin(); r[id]=b+" "+m;}
  return r;
}
std::string topo::lost(const std::set<std::string>&ids,const std::set<std::string>&rest,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  const auto ks=keys(); std::map<std::string,std::pair<int,int>> n;         // gone, left
  for (int k=0;k<2;k++) for (auto&id:k?rest:ids) if (auto i=ks.find(id);i!=ks.end()) {
    const json&d=v_.at(id).d; k?n[i->second].second++:n[i->second].first++;
    if (d["kind"]=="wifi"&&d["ap"]!="") {auto&a=n["ap "+d["ap"].get<std::string>()]; k?a.second++:a.first++;}
  }
  std::string say; const bool all=rest.empty();
  for (auto&[k,x]:n) {
    if (x.first<3||x.first<=x.second) continue;                              // most of them, and not just one or two
    outs_.push_back({now,k,x.first,x.first+x.second,all}); dirty_=true;
    if (all||x.second||x.first!=(int)ids.size()) continue;
    if (k.rfind("ap ",0)==0) say="all on the Wi-Fi point "+(names_.count(k.substr(3))?"\""+names_[k.substr(3)]+"\"":k.substr(3));       // sorts after the networks: says more
    else {const size_t a=k.find(' '),b=k.rfind(' '); say="all in the network "+k.substr(0,a)+(b>a+1?" behind the gateway "+k.substr(a+1,b-a-1):"");}
  }
  if (outs_.size()>300) outs_.erase(outs_.begin(),outs_.end()-300);
  return say;
}
json topo::map(const std::vector<pc_of>&pcs,int64_t now) const {
  std::lock_guard<std::mutex> l(mu_);
  struct seg {std::vector<const pc_of*> pcs;}; std::map<std::string,seg> segs; json none=json::array(); const auto ks=keys();
  for (auto&p:pcs) {if (auto i=ks.find(p.id);i!=ks.end()) segs[i->second].pcs.push_back(&p); else none.push_back(p.id);}
  const auto named=[&](const std::string&m){auto i=names_.find(m); return i==names_.end()?std::string():i->second;};
  json out=json::array();
  for (auto&[k,s]:segs) {
    json r={{"k",k},{"pcs",json::array()},{"aps",json::array()},{"devs",json::array()},{"risks",json::array()}};
    std::map<std::string,std::string> own,ssid; std::map<std::string,int> on_ap,on_dns; std::map<std::string,std::set<std::string>> dev;     // dev: address -> hardware addresses
    std::map<std::pair<std::string,std::string>,int> by; std::map<std::string,std::map<std::string,int>> fresh; std::vector<std::string> slow; int fast=0,down=0,up=0;
    for (auto*p:s.pcs) {
      const one&o=v_.at(p->id); const json&d=o.d; r["net"]=d["net"]; r["gw"]=d["gw"]; if (d["gwmac"]!=""||!r.contains("gwmac")) r["gwmac"]=d["gwmac"];
      json c={{"id",p->id},{"on",p->on},{"kind",d["kind"]},{"ap",d["ap"]},{"ip",d["ip"]},{"mac",d["mac"]},{"at",o.at}}; if (d.contains("mbps")) c["mbps"]=d["mbps"]; r["pcs"].push_back(c);
      if (d["mac"]!="") own[d["mac"].get<std::string>()]=p->id;
      if (d["kind"]=="wifi"&&d["ap"]!="") {on_ap[d["ap"].get<std::string>()]++; if (d["ssid"]!="") ssid[d["ap"].get<std::string>()]=d["ssid"].get<std::string>();}
      if (d["kind"]=="cable"&&d.contains("mbps")) {if (d["mbps"]<=100) slow.push_back(p->id); else if (d["mbps"]>=1000) fast++;}
      if (p->on&&now-o.at<45*60000) {up++; down+=d["gwok"]==false&&d["gwmac"]=="";}
      if (d["dns"].size()==1) if (const std::string x=d["dns"][0].get<std::string>();x.rfind("127.",0)&&x!="100.100.100.100") on_dns[x]++;      // those are on the computer itself
      for (auto&x:d["seen"]) {
        const std::string ip=x[0].get<std::string>(),m=x[1].get<std::string>(); dev[ip].insert(m); by[{ip,m}]++;
        if (p->on&&now-o.at<45*60000) fresh[ip][m]++;
      }
    }
    const int n=(int)s.pcs.size(); const std::string gw=r["gw"].get<std::string>(),gm=r["gwmac"].get<std::string>(); r["gwname"]=named(gm);
    for (auto&[m,c]:on_ap) r["aps"].push_back({{"mac",m},{"ssid",ssid[m]},{"name",named(m)},{"n",c}});
    std::vector<json> ds; for (auto&[x,c]:by) if (x.first!=gw&&!own.count(x.second)) ds.push_back({{"ip",x.first},{"mac",x.second},{"name",named(x.second)},{"what",on_dns.count(x.first)?"dns":""},{"by",c}});
    std::stable_sort(ds.begin(),ds.end(),[](const json&a,const json&b){return (a["name"]!="")>(b["name"]!="")||((a["name"]!="")==(b["name"]!="")&&a["by"]>b["by"]);});
    r["more"]=ds.size()>200?ds.size()-200:0; if (ds.size()>200) ds.resize(200); r["devs"]=ds;
    // what went wrong already comes first, what would take many computers with it after that
    json&w=r["risks"];
    const auto ago=[&](const std::string&key,json x){int c=0,alone=0; int64_t last=0; int most=0,of=0; for (auto&o:outs_) if (o.k==key&&now-o.at<30*86400000LL) {c++; alone+=!o.all; if (o.at>last) {last=o.at; most=o.n; of=o.of;}} if (c) {x["times"]=c; x["alone"]=alone; x["last"]=last; x["n"]=most; x["of"]=of; w.push_back(x);}};
    ago(k,{{"k","lost"}}); for (auto&[m,c]:on_ap) ago("ap "+m,{{"k","aplost"},{"ap",m}});
    if (down>=2&&down*2>=up) w.push_back({{"k","gwdown"},{"n",down},{"of",up}});
    for (auto&[ip,ms]:fresh) if (ms.size()>1) {json a=json::array(); for (auto&[m,c]:ms) {const auto o=own.find(m); a.push_back(o!=own.end()?json{{"mac",m},{"id",o->second}}:json{{"mac",m},{"name",named(m)}});} w.push_back({{"k","clash"},{"ip",ip},{"macs",a}});}
    if (!slow.empty()&&fast>=2&&fast>(int)slow.size()) w.push_back({{"k","slow"},{"pcs",slow},{"fast",fast}});
    if (n>=2&&!gw.empty()) w.push_back({{"k","gw"},{"n",n}});
    for (auto&[m,c]:on_ap) if (c>=2) w.push_back({{"k","ap"},{"ap",m},{"n",c}});
    for (auto&[ip,c]:on_dns) if (c>=2&&ip!=gw) w.push_back({{"k","dns"},{"ip",ip},{"n",c}});
    out.push_back(r);
  }
  std::stable_sort(out.begin(),out.end(),[](const json&a,const json&b){return a["pcs"].size()>b["pcs"].size();});
  return {{"segs",out},{"none",none}};
}
void topo::flush(int64_t now,bool force) {
  std::lock_guard<std::mutex> l(mu_); if (!dirty_||file_.empty()||(!force&&now-saved_<20000)) return;
  json j={{"pcs",json::object()},{"names",names_},{"outs",json::array()}};
  for (auto&[id,x]:v_) j["pcs"][id]={{"d",x.d},{"at",x.at}}; for (auto&o:outs_) j["outs"].push_back({o.at,o.k,o.n,o.of,o.all});
  fs::path tmp=file_; tmp+=".tmp"; {std::ofstream f(tmp,std::ios::binary|std::ios::trunc); f<<j.dump(-1,' ',false,json::error_handler_t::replace); if (!f.flush()) return;}
  std::error_code e; fs::rename(tmp,file_,e); if (!e) {dirty_=false; saved_=now;}
}
