// the picture on the cover (lock_art.hpp), as large as suits the monitor, and the teacher's words
#include "lock.hpp"
#include "lock_art.hpp"
#include <algorithm>
#include <vector>

void lock_draw(uint32_t* px,int w,int h,int stride,const std::string& text) {
  constexpr int BG[3]={0x12,0x2A,0x30},FG[3]={0xFF,0xFF,0xFF};
  const uint32_t bg=(uint32_t)(BG[0]<<16|BG[1]<<8|BG[2]);
  for (int y=0;y<h;y++) std::fill_n(px+(size_t)y*stride,w,bg);
  // unpack: the shade in the low half, the length - 1 in the high half; after 16 empty ones
  // comes how many more times
  static const std::vector<uint8_t> art=[]{
    std::vector<uint8_t> a;
    a.reserve((size_t)LOCK_ART_W*LOCK_ART_H);
    for (size_t i=0;i<sizeof LOCK_ART;i++) {
      const int b=LOCK_ART[i];
      int n=(b>>4)+1;
      if (b==0xF0&&i+1<sizeof LOCK_ART) n*=LOCK_ART[++i]+1;
      a.insert(a.end(),(size_t)n,(uint8_t)(b&15));
    }
    a.resize((size_t)LOCK_ART_W*LOCK_ART_H);
    return a;
  }();
  const double s=std::min({w*0.62/LOCK_ART_W,h*0.5/LOCK_ART_H,2.0});
  const int W=(int)(LOCK_ART_W*s),H=(int)(LOCK_ART_H*s),x0=(w-W)/2;
  if (W<1||H<1) return;
  auto mix=[&](int v,int full) {
    uint32_t c=0;
    for (int k=0;k<3;k++) c=c<<8|(uint32_t)((BG[k]*(full-v)+FG[k]*v)/full);
    return c;
  };
  // the words: as large as the line in the picture, smaller when there are many
  const int tw=w*4/5,th=(h-H)*4/5;
  int used=0;
  std::vector<uint8_t> a;
  if (!text.empty()&&tw>0&&th>0) {
    for (int size=std::max(12,(int)(60*s));;size=std::max(12,size*7/8)) {
      a.assign((size_t)tw*th,0);
      if (lock_text(text,tw,th,size,a.data())||size==12) break;
    }
    for (int y=0;y<th;y++) if (std::any_of(a.begin()+(size_t)y*tw,a.begin()+(size_t)(y+1)*tw,[](uint8_t v){return v!=0;})) used=y+1;
  }
  const int gap=used?(int)(20*s):0,y0=(h-H-gap-used)/2;
  for (int y=0;y<used;y++)
    for (int x=0;x<tw;x++) if (const int v=a[(size_t)y*tw+x]) px[(size_t)(y0+H+gap+y)*stride+(w-tw)/2+x]=mix(v,255);
  constexpr int N=3;                         // looks N x N times per pixel
  for (int y=0;y<H;y++)
    for (int x=0;x<W;x++) {
      int sum=0;
      for (int j=0;j<N;j++)
        for (int i=0;i<N;i++) {
          const int u=std::min(LOCK_ART_W-1,(int)((x+(i+0.5)/N)/s)),v=std::min(LOCK_ART_H-1,(int)((y+(j+0.5)/N)/s));
          sum+=art[(size_t)v*LOCK_ART_W+u];
        }
      if (!sum) continue;
      px[(size_t)(y+y0)*stride+x+x0]=mix(sum,15*N*N);
    }
}
