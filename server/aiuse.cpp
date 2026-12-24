#include "aiuse.hpp"
#include <algorithm>
#include <array>
#include <ctime>
#include <fstream>
#include <set>
#include <tuple>
using json=nlohmann::json; namespace fs=std::filesystem;
namespace {
const std::set<std::string> TOOLS={"claude","codex","opencode","gemini","qwen","copilot"};
std::string day(int64_t ms) {
  const time_t t=(time_t)(ms/1000); std::tm r{};
#ifdef _WIN32
  localtime_s(&r,&t);
#else
  localtime_r(&t,&r);
#endif
  char b[16]; strftime(b,sizeof b,"%Y-%m-%d",&r); return b;
}
bool is_day(const std::string&s) {if (s.size()!=10) return false; for (int i=0;i<10;i++) if (i==4||i==7?s[i]!='-':(s[i]<'0'||s[i]>'9')) return false; return true;}
std::string word(const std::string&s,size_t most) {std::string o; for (unsigned char c:s) if (c>=0x20&&c!=0x7f&&o.size()<most) o+=(char)c; while (!o.empty()&&((unsigned char)o.back()&0xc0)==0x80) o.pop_back(); if (!o.empty()&&(unsigned char)o.back()>=0xc0) o.pop_back(); return o;}
// what an agent says is looked at in every detail
json clean(const json&t) {
  json o=json::object(); if (!t.is_object()) return o;
  for (auto&[tool,x]:t.items()) {
    if (!TOOLS.count(tool)||!x.is_object()||!x.contains("days")||!x["days"].is_object()) continue;
    json d=json::object(); size_t n=0;
    for (auto&[k,ms]:x["days"].items()) {
      if (!is_day(k)||!ms.is_object()||++n>100) continue; json m=json::object();
      for (auto&[name,u]:ms.items()) if (m.size()<20&&u.is_array()&&u.size()==5&&std::all_of(u.begin(),u.end(),[](const json&v){return v.is_number_integer()&&v.get<double>()>=0&&v.get<double>()<1e15;})) m[word(name,80)]=u;
      if (!m.empty()) d[k]=m;
    }
    if (d.empty()) continue; o[tool]={{"days",d}};
    if (x.contains("limit")&&x["limit"].is_object()) {
      const json&l=x["limit"]; auto num=[&](const char*k){return l.contains(k)&&l[k].is_number()?std::clamp(l[k].get<double>(),0.0,1e12):0.0;};
      o[tool]["limit"]={{"used",num("used")},{"minutes",(int64_t)num("minutes")},{"resets",(int64_t)num("resets")}};
    }
  }
  return o;
}
}
void aiuse::open(const fs::path&f) {
  std::lock_guard<std::mutex> l(mu_); file_=f; std::ifstream i(f,std::ios::binary); const json j=i?json::parse(i,nullptr,false):json(); if (!j.is_object()) return;
  for (auto&[pc,w]:j.items()) if (w.is_object()) for (auto&[who,x]:w.items()) if (x.is_object()&&x.contains("tools")&&x.contains("at")&&x["at"].is_number_integer()) v_[pc][who]={clean(x["tools"]),x["at"]};
}
void aiuse::set(const std::string&pc,const json&d,int64_t now) {
  const json t=clean(d.contains("tools")?d["tools"]:json()); const std::string who=word(d.contains("who")&&d["who"].is_string()?d["who"].get<std::string>():"",64);
  std::lock_guard<std::mutex> l(mu_); if (v_.size()>=1000&&!v_.count(pc)) return; auto&p=v_[pc];
  if (t.empty()) {if (!p.count(who)) {if (p.empty()) v_.erase(pc); return;}}
  if (!p.count(who)&&p.size()>=20) p.erase(std::min_element(p.begin(),p.end(),[](const auto&a,const auto&b){return a.second.at<b.second.at;}));
  p[who]={t,now}; dirty_=true;
}
void aiuse::drop(const std::string&pc) {std::lock_guard<std::mutex> l(mu_); if (v_.erase(pc)) dirty_=true;}
json aiuse::list(int days,int64_t now) const {
  const std::string from=day(now-(int64_t)(days-1)*86400000); std::lock_guard<std::mutex> l(mu_);
  json rows=json::array(),lim=json::array(),ds=json::array(); std::map<std::pair<std::string,std::string>,std::array<int64_t,2>> by; std::set<std::string> pcs;
  for (auto&[pc,w]:v_) for (auto&[who,x]:w) for (auto&[tool,t]:x.tools.items()) {
    std::map<std::string,std::array<int64_t,5>> m; std::map<std::string,std::string> last;
    for (auto&[d,ms]:t["days"].items()) if (d>=from) for (auto&[name,u]:ms.items()) {
      auto&s=m[name]; for (int k=0;k<5;k++) s[k]+=u[k].get<int64_t>(); last[name]=std::max(last[name],d); auto&b=by[{d,tool}]; b[0]+=u[0].get<int64_t>(); b[1]+=u[1].get<int64_t>()+u[2].get<int64_t>();
    }
    for (auto&[name,s]:m) {rows.push_back({{"pc",pc},{"who",who},{"tool",tool},{"model",name},{"n",s[0]},{"in",s[1]},{"out",s[2]},{"read",s[3]},{"write",s[4]},{"last",last[name]}}); pcs.insert(pc);}
    if (t.contains("limit")&&t["limit"]["resets"].get<int64_t>()*1000>now) {json y=t["limit"]; y["pc"]=pc; y["who"]=who; lim.push_back(y);}
  }
  for (auto&[k,b]:by) ds.push_back({k.first,k.second,b[0],b[1]});
  return {{"from",from},{"to",day(now)},{"rows",rows},{"days",ds},{"limits",lim},{"pcs",pcs.size()}};
}
void aiuse::flush(int64_t now,bool force) {
  std::lock_guard<std::mutex> l(mu_); if (!dirty_||file_.empty()||(!force&&now-saved_<60000)) return;
  json j=json::object(); const std::string old=day(now-95ll*86400000);
  for (auto&[pc,w]:v_) for (auto&[who,x]:w) {for (auto&t:x.tools) for (auto i=t["days"].begin();i!=t["days"].end();) if (i.key()<old) i=t["days"].erase(i); else ++i; j[pc][who]={{"tools",x.tools},{"at",x.at}};}
  fs::path t=file_; t+=".tmp"; std::error_code e; {std::ofstream f(t,std::ios::binary|std::ios::trunc); fs::permissions(t,fs::perms::owner_read|fs::perms::owner_write,e); f<<j.dump(-1,' ',false,json::error_handler_t::replace); if (!f.flush()) return;}
  fs::rename(t,file_,e); if (!e) {dirty_=false; saved_=now;}
}
