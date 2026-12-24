#include "sound.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
using json=nlohmann::json;
// what goes in is checked by the caller: names of devices come from pactl itself
static std::string quote(const std::string&s) {std::string r="'"; for (char c:s) r+=c=='\''?std::string("'\\''"):std::string(1,c); return r+"'";}
static bool pactl(const std::string&args,std::string&out) {
  out.clear();
  FILE*p=popen(("LC_ALL=C timeout 3 pactl "+args+" 2>/dev/null").c_str(),"r"); if (!p) return false;
  char b[4096]; for (size_t n;(n=fread(b,1,sizeof b,p))>0;) if (out.size()<4u<<20) out.append(b,n);
  return pclose(p)==0;
}
static std::string line(std::string s) {while (!s.empty()&&(s.back()=='\n'||s.back()==' ')) s.pop_back(); return s;}
static bool list(const char*what,json&j) {std::string o; if (!pactl(std::string("-f json list ")+what,o)) return false; j=json::parse(o,nullptr,false); return j.is_array();}
static std::string text(const json&x,const char*k) {return x.is_object()&&x.contains(k)&&x[k].is_string()?x[k].get<std::string>():"";}
static bool real_mic(const json&x) {const std::string n=text(x,"name"); return n.size()<8||n.compare(n.size()-8,8,".monitor")!=0;}
json sound_state(std::string&why) {
  json sinks,sources,r={{"outs",json::array()},{"mics",0}}; std::string def;
  if (!list("sinks",sinks)||!pactl("get-default-sink",def)) {why="no sound system"; return r;}
  def=line(def);
  for (auto&x:sinks) {
    const std::string n=text(x,"name"); if (n.empty()) continue;
    r["outs"].push_back({{"id",n},{"name",text(x,"description").empty()?n:text(x,"description")},{"def",n==def}});
    if (n!=def) continue;
    r["mute"]=x.contains("mute")&&x["mute"]==true;
    int v=-1; if (x.contains("volume")&&x["volume"].is_object()) for (auto&c:x["volume"]) v=std::max(v,atoi(text(c,"value_percent").c_str()));
    if (v>=0) r["vol"]=std::min(v,100);
  }
  if (list("sources",sources)) r["mics"]=(int)std::count_if(sources.begin(),sources.end(),real_mic);
  return r;
}
std::string sound_set(const json&m) {
  std::string o,why;
  if (m.contains("out")) {
    json sinks; const std::string id=text(m,"out"); if (!list("sinks",sinks)) return "no sound system";
    if (std::none_of(sinks.begin(),sinks.end(),[&](const json&x){return text(x,"name")==id;})) return "unknown device";
    if (!pactl("set-default-sink "+quote(id),o)) return "failed";
  }
  if (m.contains("vol")&&m["vol"].is_number_integer()&&!pactl("set-sink-volume @DEFAULT_SINK@ "+std::to_string(std::clamp(m["vol"].get<int>(),0,100))+"%",o)) return "no sound system";
  if (m.contains("mute")&&m["mute"].is_boolean()&&!pactl(std::string("set-sink-mute @DEFAULT_SINK@ ")+(m["mute"]==true?"1":"0"),o)) return "no sound system";
  return why;
}
std::string sound_mics(bool off) {
  json v; std::string o; if (!list("sources",v)) return "no sound system";
  bool bad=false;
  for (auto&x:v) if (real_mic(x)&&(x.contains("mute")&&x["mute"]==true)!=off) bad=!pactl("set-source-mute "+quote(text(x,"name"))+(off?" 1":" 0"),o)||bad;
  return bad?"failed":"";
}
