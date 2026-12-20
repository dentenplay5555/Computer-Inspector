// the picture on the cover (lock_art.hpp), as large as suits the monitor
#include "lock.hpp"
#include "lock_art.hpp"
#include <algorithm>
#include <vector>

void lock_draw(uint32_t* px,int w,int h,int stride) {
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
  const int W=(int)(LOCK_ART_W*s),H=(int)(LOCK_ART_H*s),x0=(w-W)/2,y0=(h-H)/2;
  if (W<1||H<1) return;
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
      constexpr int FULL=15*N*N;
      uint32_t c=0;
      for (int k=0;k<3;k++) c=c<<8|(uint32_t)((BG[k]*(FULL-sum)+FG[k]*sum)/FULL);
      px[(size_t)(y+y0)*stride+x+x0]=c;
    }
}
