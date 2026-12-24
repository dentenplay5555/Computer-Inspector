#include "draw.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace {
constexpr size_t MAX_STROKES=1000,MAX_POINTS=200000;
}

int sketch::feed(const std::string& line) {
  std::istringstream in(line);
  std::string k;
  uint32_t id=0;
  in>>k;
  if (k=="c") {
    const bool had=!all_.empty();
    all_.clear(); points_=0;
    return had?2:0;
  }
  if (!(in>>id)) return 0;
  auto it=std::find_if(all_.begin(),all_.end(),[&](const stroke& s){return s.id==id;});
  if (k=="u") {
    if (it==all_.end()) return 0;
    points_-=it->p.size()/2;
    all_.erase(it);
    return 2;
  }
  if (k=="s") {
    std::string rgb;
    int w=0;
    if (it!=all_.end()||all_.size()>=MAX_STROKES||!(in>>rgb>>w)||rgb.size()!=6||rgb.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos) return 0;
    stroke s;
    s.id=id; s.rgb=(uint32_t)std::stoul(rgb,nullptr,16); s.width=std::clamp(w,1,100);
    all_.push_back(std::move(s));
    return 0;
  }
  if (k=="p") {
    if (it==all_.end()) return 0;
    int x,y;
    bool more=false;
    while (points_<MAX_POINTS&&in>>x>>y) {
      it->p.push_back((int16_t)std::clamp(x,0,10000));
      it->p.push_back((int16_t)std::clamp(y,0,10000));
      points_++; more=true;
    }
    return more?1:0;
  }
  return 0;
}

// a round pen: each pixel gets the share of it that lies within the line, and keeps the
// largest share any line gave it, in the colour of that line
void sketch::paint(const stroke& s,size_t from,uint32_t* px,int w,int h,int stride) const {
  const size_t n=s.p.size()/2;
  if (!n||from>=n) return;
  const double r=std::max(1.0,s.width*h/2000.0);
  const double sx=w/10000.0,sy=h/10000.0;
  auto pt=[&](size_t i){return std::pair<double,double>{s.p[i*2]*sx,s.p[i*2+1]*sy};};
  auto seg=[&](std::pair<double,double> A,std::pair<double,double> B) {
    const auto [ax,ay]=A;
    const auto [bx,by]=B;
    const int x0=std::max(0,(int)std::floor(std::min(ax,bx)-r-1)),x1=std::min(w-1,(int)std::ceil(std::max(ax,bx)+r+1));
    const int y0=std::max(0,(int)std::floor(std::min(ay,by)-r-1)),y1=std::min(h-1,(int)std::ceil(std::max(ay,by)+r+1));
    const double dx=bx-ax,dy=by-ay,len2=dx*dx+dy*dy;
    for (int y=y0;y<=y1;y++)
      for (int x=x0;x<=x1;x++) {
        const double px_=x+0.5-ax,py_=y+0.5-ay;
        const double t=len2>0?std::clamp((px_*dx+py_*dy)/len2,0.0,1.0):0.0;
        const double ex=px_-t*dx,ey=py_-t*dy;
        const double a=std::clamp(r+0.5-std::sqrt(ex*ex+ey*ey),0.0,1.0);
        if (a<=0) continue;
        uint32_t& o=px[(size_t)y*stride+x];
        const uint32_t al=(uint32_t)std::lround(a*255);
        if (al<=(o>>24)) continue;
        auto ch=[&](int sh){return ((s.rgb>>sh)&255)*al/255;};
        o=al<<24|ch(16)<<16|ch(8)<<8|ch(0);
      }
  };
  if (n==1) seg(pt(0),pt(0));                // a dot
  for (size_t i=from==0?0:from-1;i+1<n;i++) seg(pt(i),pt(i+1));
}

void sketch::paint_all(uint32_t* px,int w,int h,int stride) {
  for (int y=0;y<h;y++) std::fill(px+(size_t)y*stride,px+(size_t)y*stride+w,0u);
  for (auto& s:all_) {paint(s,0,px,w,h,stride); s.done=s.p.size()/2;}
}
void sketch::paint_new(uint32_t* px,int w,int h,int stride) {
  for (auto& s:all_) {
    const size_t n=s.p.size()/2;
    if (s.done<n) paint(s,s.done,px,w,h,stride);
    s.done=n;
  }
}
