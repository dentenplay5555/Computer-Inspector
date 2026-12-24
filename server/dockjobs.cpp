#include "dockjobs.hpp"
#include "common/keys.hpp"
#include <algorithm>
#include <cmath>
using json=nlohmann::json;
static std::string str(const json&j,const char*k) {return j.is_object()&&j.contains(k)&&j[k].is_string()?j[k].get<std::string>():"";}
static bool yes(const json&j,const char*k) {return j.contains(k)&&j[k]==true;}
static bool letter(char c) {return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9');}
static bool only(const std::string&s,const char*more) {return std::all_of(s.begin(),s.end(),[&](char c){return letter(c)||(c&&std::string(more).find(c)!=std::string::npos);});}

std::string dockjobs::add(const std::string&by,const std::string&what,json spec,const std::vector<std::string>&ids,const std::map<std::string,std::string>&cannot,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  job j; j.id=rand_hex(8); j.by=by; j.what=what; j.kind=str(spec,"kind"); j.of=str(spec,"image"); j.name=str(spec,str(spec,"project").empty()?"name":"project"); j.at=now; spec["type"]="docker_make"; spec["job"]=j.id; j.spec=std::move(spec);
  for (auto&i:ids) {one o; o.at=now; if (auto c=cannot.find(i);c!=cannot.end()) {o.st="fail"; o.why=c->second;} j.pcs[i]=o;}
  v_.push_front(std::move(j)); const std::string id=v_.front().id;
  auto busy=[](const job&x){return std::any_of(x.pcs.begin(),x.pcs.end(),[](auto&p){return p.second.st=="wait"||p.second.st=="run";});};
  for (size_t i=v_.size();v_.size()>30&&i-->0;) if (!busy(v_[i])) v_.erase(v_.begin()+(long)i);
  return id;
}
std::vector<dockjobs::send> dockjobs::next(int64_t now,std::vector<end>&ended) {
  std::lock_guard<std::mutex> l(mu_); std::vector<send> out; int n=0;
  for (auto&j:v_) for (auto&[pc,o]:j.pcs) if (o.st=="run") {
    if (now-o.at>LATE) {o.st="fail"; o.why="no answer"; ended.push_back({pc,j.by,j.what,o.why,{}});} else n++;
  }
  for (auto i=v_.rbegin();i!=v_.rend();++i) {
    bool left=false;
    for (auto&[pc,o]:i->pcs) if (o.st=="wait") {if (n>=AT_ONCE) {left=true; break;} o.st="run"; o.at=now; n++; out.push_back({pc,i->spec});}
    if (!left) i->spec=nullptr;                 // it may hold passwords
  }
  return out;
}
bool dockjobs::said(const std::string&pc,const json&m,int64_t now,end&e) {
  std::lock_guard<std::mutex> l(mu_); const std::string id=str(m,"job"),st=str(m,"st");
  for (auto&j:v_) if (j.id==id) {
    auto i=j.pcs.find(pc); if (i==j.pcs.end()||i->second.st!="run") return false;
    one&o=i->second; o.at=now;
    o.text=str(m,"text").substr(0,20); o.line=str(m,"line").substr(0,200); o.why=str(m,"why").substr(0,500); o.note=str(m,"note").substr(0,40);
    o.pct=m.contains("pct")&&m["pct"].is_number_integer()?std::clamp(m["pct"].get<int>(),0,100):-1; o.risks.clear();
    if (m.contains("risks")&&m["risks"].is_array()) for (auto&r:m["risks"]) if (r.is_string()&&o.risks.size()<41) o.risks.push_back(r.get<std::string>().substr(0,300));
    if (st!="ok"&&st!="fail"&&st!="ask") return false;
    if (st=="fail"&&o.why.empty()) o.why="failed";
    o.st=st; if (st=="ask") return false;       // nothing was done
    e={pc,j.by,j.what,st=="ok"?"":o.why,o.risks}; return true;
  }
  return false;
}
void dockjobs::known(const std::string&pc,const json&list,int64_t now,std::vector<end>&ended) {
  std::vector<std::string> has;
  if (list.is_array()) for (auto&m:list) if (m.is_object()) {has.push_back(str(m,"job")); end e; if (said(pc,m,now,e)) ended.push_back(e);}
  std::lock_guard<std::mutex> l(mu_);
  for (auto&j:v_) if (auto i=j.pcs.find(pc);i!=j.pcs.end()&&i->second.st=="run"&&std::find(has.begin(),has.end(),j.id)==has.end()) {i->second.st="fail"; i->second.why="the helper was restarted"; ended.push_back({pc,j.by,j.what,i->second.why,{}});}
}
bool dockjobs::stop(const std::string&id,std::string&what) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&j:v_) if (j.id==id) {what=j.what; for (auto&[pc,o]:j.pcs) if (o.st=="wait") {o.st="fail"; o.why="called off";} j.spec=nullptr; return true;}
  return false;
}
json dockjobs::say() const {
  std::lock_guard<std::mutex> l(mu_); json v=json::array();
  for (auto&j:v_) {
    json p=json::array();
    for (auto&[pc,o]:j.pcs) {
      json x={{"id",pc},{"st",o.st}};
      for (auto&[k,s]:{std::pair{"text",&o.text},{"line",&o.line},{"why",&o.why},{"note",&o.note}}) if (!s->empty()) x[k]=*s;
      if (o.pct>=0) x["pct"]=o.pct;
      if (!o.risks.empty()) x["risks"]=o.risks;
      p.push_back(x);
    }
    v.push_back({{"id",j.id},{"kind",j.kind},{"what",j.what},{"name",j.name},{"image",j.of},{"by",j.by},{"at",j.at},{"pcs",p}});
  }
  return v;
}

// a line as in a terminal: spaces divide, "..." and '...' keep together, \ takes the next one as it is
static bool words(const std::string&s,json&v) {
  std::string w; char q=0; bool on=false; v=json::array();
  for (size_t i=0;i<s.size();i++) {
    const char c=s[i];
    if (q) {if (c==q) q=0; else if (c=='\\'&&q=='"'&&i+1<s.size()&&(s[i+1]=='"'||s[i+1]=='\\')) w+=s[++i]; else w+=c; continue;}
    if (c=='"'||c=='\'') {q=c; on=true;}
    else if (c=='\\'&&i+1<s.size()) {w+=s[++i]; on=true;}
    else if (c==' '||c=='\t'||c=='\n'||c=='\r') {if (on) v.push_back(w); w.clear(); on=false;}
    else {w+=c; on=true;}
  }
  if (on) v.push_back(w);
  return !q&&v.size()<=200;
}
static int port(const std::string&s) {if (s.empty()||s.size()>5||s.find_first_not_of("0123456789")!=std::string::npos) return 0; const int n=std::stoi(s); return n<65536?n:0;}
std::string dockjobs::spec(const std::string&kind,const json&j,json&o,std::string&what) {
  o={{"kind",kind}}; if (yes(j,"risky")) o["risky"]=true;
  if (kind=="up"||kind=="down") {
    const std::string p=str(j,"project");
    if (p.empty()||p.size()>63||p[0]=='-'||p[0]=='_'||p.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")!=std::string::npos) return "project";
    o["project"]=p; what="Compose project "+p+(kind=="up"?" started":yes(j,"volumes")?" taken down with its volumes":" taken down");
    if (kind=="down") {o["volumes"]=yes(j,"volumes"); return "";}
    const std::string y=str(j,"yaml"); if (y.find_first_not_of(" \t\r\n")==std::string::npos||y.size()>200*1024) return "yaml";
    o["yaml"]=y; return "";
  }
  if (kind!="run"&&kind!="pull") return "kind";
  const std::string image=str(j,"image");
  if (image.empty()||image.size()>255||!letter(image[0])||!only(image,"._-/:@")||image.find("..")!=std::string::npos||image.find("//")!=std::string::npos) return "image";
  o["image"]=image; what="image "+image+" downloaded"; if (kind=="pull") return "";
  const std::string name=str(j,"name"); if (!name.empty()&&(name.size()<2||name.size()>63||!letter(name[0])||!only(name,"_.-"))) return "name";
  o["name"]=name; what="container "+(name.empty()?"":"\""+name+"\" ")+"from "+image+" created";
  json cmd; if (!words(str(j,"command"),cmd)) return "command";
  o["cmd"]=cmd;
  auto list=[&](const char*k){return j.contains(k)&&j[k].is_array()&&j[k].size()<=100?j[k]:json::array();};
  for (auto k:{"env","ports","volumes"}) if (j.contains(k)&&(!j[k].is_array()||j[k].size()>100||!std::all_of(j[k].begin(),j[k].end(),[](const json&x){return x.is_string();}))) return k;
  o["env"]=json::array(); o["ports"]=json::array(); o["mounts"]=json::array();
  for (auto&x:list("env")) {
    const std::string s=x.get<std::string>(); const size_t e=s.find('=');
    if (e==std::string::npos||!e||s.size()>8000||s[0]=='='||(s[0]>='0'&&s[0]<='9')||!only(s.substr(0,e),"_.-")||s.find('\0')!=std::string::npos) return "env";
    o["env"].push_back(s);
  }
  // [address:]port here:port inside[/udp]. without an address only this computer reaches it
  for (auto&x:list("ports")) {
    std::string s=x.get<std::string>(),proto="tcp",ip="127.0.0.1"; if (const size_t c=s.find('/');c!=std::string::npos) {proto=s.substr(c+1); s=s.substr(0,c);}
    const size_t b=s.rfind(':'); if (b==std::string::npos||(proto!="tcp"&&proto!="udp")) return "ports";
    const int in=port(s.substr(b+1)); s=s.substr(0,b); if (const size_t c=s.rfind(':');c!=std::string::npos) {ip=s.substr(0,c); s=s.substr(c+1);}
    const int out=port(s); if (!in||!out||(ip!="127.0.0.1"&&ip!="0.0.0.0")) return "ports";
    o["ports"].push_back({{"host",out},{"inside",in},{"proto",proto},{"open",ip=="0.0.0.0"}});
  }
  // name:/inside or /folder/here:/inside, and :ro when it may only be read
  for (auto&x:list("volumes")) {
    std::string s=x.get<std::string>(); bool ro=false;
    if (s.size()>3&&(s.compare(s.size()-3,3,":ro")==0||s.compare(s.size()-3,3,":rw")==0)) {ro=s.back()=='o'; s.resize(s.size()-3);}
    const size_t c=s.rfind(":/"); if (c==std::string::npos||!c||s.size()>1000||s.size()-c<3) return "volumes";
    const std::string from=s.substr(0,c); const bool path=from[0]=='/'||(from.size()>2&&letter(from[0])&&from[1]==':'&&(from[2]=='\\'||from[2]=='/'));
    if (!path&&(!letter(from[0])||from.size()<2||from.size()>200||!only(from,"_.-"))) return "volumes";
    o["mounts"].push_back({{"from",from},{"to",s.substr(c+1)},{"ro",ro}});
  }
  if (j.contains("memory")&&!j["memory"].is_null()) {if (!j["memory"].is_number_integer()||j["memory"].get<int64_t>()<6||j["memory"].get<int64_t>()>16*1024*1024) return "memory"; o["mem"]=j["memory"];}
  if (j.contains("cpus")&&!j["cpus"].is_null()) {
    double c=0; if (j["cpus"].is_number()) c=j["cpus"].get<double>(); else {const std::string s=str(j,"cpus"); if (s.empty()||s.size()>8||s.find_first_not_of("0123456789.")!=std::string::npos||s.find_first_of("0123456789")==std::string::npos) return "cpus"; c=std::strtod(s.c_str(),nullptr);}
    if (!(c>=.01&&c<=1024)) return "cpus"; o["cpus"]=c;
  }
  const std::string re=str(j,"restart"); if (!re.empty()&&re!="no"&&re!="on-failure"&&re!="unless-stopped"&&re!="always") return "restart";
  o["restart"]=re.empty()?"no":re;
  for (auto k:{"privileged","hostnet","fresh"}) if (yes(j,k)) o[k]=true;
  return "";
}
