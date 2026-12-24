#include "look.hpp"
#include "aiuse.hpp"
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <set>
using json=nlohmann::json;

json ping_say(const char*to,const std::string&host,int sent,const std::vector<double>&ms) {
  json j={{"to",to},{"host",host},{"sent",sent},{"got",ms.size()}};
  if (ms.empty()) return j;
  double sum=0,jit=0;
  for (size_t i=0;i<ms.size();i++) {sum+=ms[i]; if (i) jit+=std::fabs(ms[i]-ms[i-1]);}
  j["ms"]=std::round(sum/ms.size()*10)/10;
  j["jitter"]=ms.size()<2?0:std::round(jit/(ms.size()-1)*10)/10;
  return j;
}
json look_top(json all) {
  std::set<size_t> in;
  std::vector<size_t> o(all.size());
  for (const char*k:{"cpu","ram","net"}) {
    const std::string key=k;
    const auto v=[&](size_t i){const json&p=all[i]; return key=="net"?p.value("rx",0.0)+p.value("tx",0.0)+p.value("conns",0)*1e-6:p.value(key,0.0);};
    for (size_t i=0;i<o.size();i++) o[i]=i;
    std::sort(o.begin(),o.end(),[&](size_t a,size_t b){return v(a)>v(b);});
    for (size_t i=0;i<o.size()&&i<15;i++) if (v(o[i])>0) in.insert(o[i]);
  }
  for (size_t i=0;i<all.size();i++) if (all[i].value("hung",false)) in.insert(i);
  json out=json::array();
  for (size_t i:in) if (out.size()<60) out.push_back(all[i]);
  return out;
}
json look_ai() {
#ifdef _WIN32
  const wchar_t*h=_wgetenv(L"USERPROFILE");
#else
  const char*h=std::getenv("HOME");
#endif
  static std::mutex mu; std::lock_guard<std::mutex> l(mu); static AiUse a(h&&*h?std::filesystem::path(h):std::filesystem::path("/nonexistent")); return a.look();
}
Looker::~Looker() {
  {std::lock_guard<std::mutex> l(mu_); end_=true;}
  cv_.notify_all();
  if (th_.joinable()) th_.join();
}
void Looker::ask(const json&m) {
  std::lock_guard<std::mutex> l(mu_);
  if (q_.size()>=8) return;                  // the server gives up by itself
  q_.push_back(m);
  if (!th_.joinable()) th_=std::thread([this]{run();});
  cv_.notify_all();
}
void Looker::run() {
  for (;;) {
    json m;
    {
      std::unique_lock<std::mutex> l(mu_);
      cv_.wait(l,[&]{return end_||!q_.empty();});
      if (end_) return;
      m=q_.front(); q_.pop_front();
    }
    const std::string what=m.contains("what")&&m["what"].is_string()?m["what"].get<std::string>():"";
    json a={{"type","look_ack"},{"n",m["n"]},{"ok",true}};
    try {
      if (what=="procs") a["data"]=look_top(look_procs());
      else if (what=="net") a["data"]=look_net(server_);
      else if (what=="inv") a["data"]=look_inv();
      else if (what=="topo") a["data"]=look_topo();
      else if (what=="ai") a["data"]=look_ai();
      else {a["ok"]=false; a["why"]="unknown";}
    } catch (const std::exception&) {a["ok"]=false; a["why"]="failed";}
    say_(a);
  }
}
