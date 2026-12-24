#pragma once
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
// "ask the teacher" in the notification area: beside the clock on windows, in the menu bar on
// macos, in the tray of linux desktops that have one (README "Student messages")

// the page it opens, "" takes the icon away; news: a red dot for an answer that was not seen yet.
// returns at once, from any thread
void tray(const std::string&url,bool news);
#ifdef __APPLE__
int tray_main();                             // agent --tray-window: the icon itself (tray_mac.mm)
void mac_icon(const std::string&file);       // the same picture for the shortcut
#endif

// the picture, 64 x 64: a speech bubble. tray_art() draws the same shapes, and agent/chat.ico is
// made from it
constexpr const char*TRAY_SVG="<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\"><rect x=\"2\" y=\"2\" width=\"60\" height=\"60\" rx=\"14\" fill=\"#0f766e\"/>"
  "<path d=\"M20 13h24a9 9 0 0 1 9 9v12a9 9 0 0 1-9 9H33L21 54V43h-1a9 9 0 0 1-9-9V22a9 9 0 0 1 9-9z\" fill=\"#fff\"/>"
  "<g fill=\"#0f766e\"><circle cx=\"21.5\" cy=\"28\" r=\"4\"/><circle cx=\"32\" cy=\"28\" r=\"4\"/><circle cx=\"42.5\" cy=\"28\" r=\"4\"/></g></svg>";
// n x n points, 0xAARRGGBB, not multiplied with the alpha
inline std::vector<uint32_t> tray_art(int n,bool news) {
  const auto box=[](double x,double y,double l,double t,double r,double b,double c) {
    const double dx=std::fmax(std::fmax(l+c-x,x-(r-c)),0),dy=std::fmax(std::fmax(t+c-y,y-(b-c)),0);
    return x>=l&&x<=r&&y>=t&&y<=b&&dx*dx+dy*dy<=c*c;
  };
  const auto dot=[](double x,double y,double cx,double cy,double r) {return (x-cx)*(x-cx)+(y-cy)*(y-cy)<=r*r;};
  const auto at=[&](double x,double y)->uint32_t {
    if (news&&dot(x,y,49,15,15)) return dot(x,y,49,15,12)?0xffdc2626:0xffffffff;
    if (!box(x,y,2,2,62,62,14)) return 0;
    const bool tail=y>=42&&x>=21&&x-21<=(54-y)*12/11;
    if (!tail&&!box(x,y,11,13,53,43,9)) return 0xff0f766e;
    return dot(x,y,21.5,28,4)||dot(x,y,32,28,4)||dot(x,y,42.5,28,4)?0xff0f766e:0xffffffff;
  };
  constexpr int F=6;                         // f x f samples for each point
  std::vector<uint32_t> v((size_t)n*n);
  for (int j=0;j<n;j++) for (int i=0;i<n;i++) {
    unsigned a=0,c[3]={0,0,0};
    for (int k=0;k<F*F;k++) {
      const uint32_t p=at((i+(k%F+.5)/F)*64/n,(j+(k/F+.5)/F)*64/n);
      if (!p) continue;
      a++; for (int q=0;q<3;q++) c[q]+=p>>(16-8*q)&255;
    }
    if (a) v[(size_t)j*n+i]=(a*255/(F*F))<<24|(c[0]/a)<<16|(c[1]/a)<<8|c[2]/a;
  }
  return v;
}
