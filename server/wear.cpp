#include "wear.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
namespace fs=std::filesystem;
using json=nlohmann::json;

void wear::open(const fs::path&file) {
  std::lock_guard<std::mutex> l(mu_);
  file_=file; v_.clear();
  std::ifstream f(file,std::ios::binary); const json j=f?json::parse(f,nullptr,false):json();
  if (j.is_object()) for (auto&[id,a]:j.items()) if (a.is_array()) for (auto&x:a) if (x.is_array()&&x.size()==7&&std::all_of(x.begin(),x.end(),[](const json&n){return n.is_number();}))
    v_[id].push_back({x[0].get<int64_t>(),x[1].get<double>(),x[2].get<double>(),x[3].get<double>(),x[4].get<int>(),x[5].get<int64_t>(),x[6].get<int>()});
}
void wear::add(const std::string&pc,const now_of&x,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  auto&v=v_[pc]; const int64_t d=now/DAY;
  if (v.empty()||v.back().d<d) {v.push_back({}); v.back().d=d; if (v.size()>(size_t)DAYS) v.erase(v.begin());}
  day&t=v.back(); dirty_=true;
  if (x.disk>=0) t.disk=x.disk;                            // the last one of the day
  if (x.temp>0) {t.tsum+=x.temp; t.tn++; t.tmax=std::max(t.tmax,(double)x.temp);}
  if (x.up>=0) t.up=x.up;
  if (x.bat>0) t.bat=x.bat;
}
void wear::drop(const std::string&pc) {std::lock_guard<std::mutex> l(mu_); if (v_.erase(pc)) dirty_=true;}
void wear::save(bool force,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  if (!dirty_||file_.empty()||(!force&&now-saved_<3600000)) return;
  json j=json::object();
  for (auto&[id,v]:v_) {json&a=j[id]=json::array(); for (auto&t:v) a.push_back({t.d,std::round(t.disk*10)/10,t.tsum,t.tmax,t.tn,t.up,t.bat});}
  fs::path tmp=file_; tmp+=".tmp";
  {std::ofstream f(tmp,std::ios::binary|std::ios::trunc); f<<j.dump(-1,' ',false,json::error_handler_t::replace); if (!f.flush()) return;}
  std::error_code e; fs::rename(tmp,file_,e); if (!e) {dirty_=false; saved_=now;}
}
json wear::find(const std::vector<std::string>&pcs,const std::map<std::string,std::pair<std::vector<int64_t>,std::vector<int64_t>>>&bad,int64_t now) const {
  std::lock_guard<std::mutex> l(mu_);
  json out=json::array(),few=json::array(); const int64_t today=now/DAY;
  const auto days_of=[](const std::vector<int64_t>&v){std::set<int64_t> s; for (auto t:v) s.insert(t/DAY); return s.size();};
  for (auto&pc:pcs) {
    json why=json::array(); size_t days=0;
    if (auto i=v_.find(pc);i!=v_.end()) {
      const auto&v=i->second; days=v.size();
      // the disk: full for some days, or a steady rise that reaches the end within 45 days
      std::vector<std::pair<double,double>> p; int full=0; double last=-1;
      for (auto&t:v) if (t.disk>=0&&t.d>today-30) {p.push_back({(double)(t.d-today),t.disk}); last=t.disk;}
      for (size_t k=p.size()>5?p.size()-5:0;k<p.size();k++) full+=p[k].second>=92;
      if (full>=3&&last>=92) why.push_back({{"k","full"},{"now",std::round(last)},{"days",full}});
      else if (p.size()>=7&&p.back().first-p.front().first>=9&&last>=60) {
        double n=(double)p.size(),sx=0,sy=0,sxx=0,sxy=0,syy=0;
        for (auto&[x,y]:p) {sx+=x; sy+=y; sxx+=x*x; sxy+=x*y; syy+=y*y;}
        const double dx=n*sxx-sx*sx,dy=n*syy-sy*sy,b=dx>0?(n*sxy-sx*sy)/dx:0,r2=dx>0&&dy>0?(n*sxy-sx*sy)*(n*sxy-sx*sy)/(dx*dy):0;
        const double left=b>0?(98-last)/b:1e9;
        if (b>=.15&&r2>=.7&&left<=45) why.push_back({{"k","fills"},{"now",std::round(last)},{"was",std::round(p.front().second)},{"span",(int)(p.back().first-p.front().first)},{"left",(int)std::max(1.,std::round(left))},{"days",p.size()}});
      }
      // the temperature: hot on most days of use, or clearly hotter than it used to be
      std::vector<double> avg,top; for (auto&t:v) if (t.tn>=10) {avg.push_back(t.tsum/t.tn); top.push_back(t.tmax);}
      const size_t m=std::min<size_t>(7,avg.size()); int hot=0; double a=0,w=0,peak=0;
      for (size_t k=avg.size()-m;k<avg.size();k++) {hot+=top[k]>=90||avg[k]>=80; a+=avg[k]; peak=std::max(peak,top[k]);}
      if (m>=5&&hot>=4) why.push_back({{"k","hot"},{"avg",std::round(a/m)},{"top",peak},{"days",hot},{"of",m}});
      else if (avg.size()>=17) {
        for (size_t k=0;k<avg.size()-m;k++) w+=avg[k];
        w/=(double)(avg.size()-m); a/=(double)m;
        if (a-w>=10&&a>=60) why.push_back({{"k","hotter"},{"avg",std::round(a)},{"was",std::round(w)},{"days",m}});
      }
      // the battery, on several days
      int weak=0,bn=0,bl=0; for (size_t k=v.size()>10?v.size()-10:0;k<v.size();k++) if (v[k].bat>0) {bn++; weak+=v[k].bat<60; bl=v[k].bat;}
      if (weak>=3&&weak*2>bn&&bl<60) why.push_back({{"k","bat"},{"now",bl},{"days",weak}});
      // never restarted
      if (v.size()>=2&&v.back().d>=today-1&&v.back().up>=30ll*86400&&v[v.size()-2].up>=0) why.push_back({{"k","up"},{"days",v.back().up/86400}});
    }
    if (auto i=bad.find(pc);i!=bad.end()) {
      const auto&[c,h]=i->second;
      if (c.size()>=3&&days_of(c)>=2) why.push_back({{"k","crash"},{"n",c.size()},{"days",days_of(c)}});
      if (h.size()>=10&&days_of(h)>=3) why.push_back({{"k","hang"},{"n",h.size()},{"days",days_of(h)}});
    }
    if (!why.empty()) out.push_back({{"id",pc},{"days",days},{"why",why}});
    else if (days<7) few.push_back(pc);
  }
  return {{"pcs",out},{"few",few}};
}
