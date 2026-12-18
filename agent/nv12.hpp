#pragma once
// turns the changed lines of a screen picture into what the h.264 encoders take, on several cores
#if defined(_M_X64)||defined(__SSE2__)
#include <emmintrin.h>
#define CI_SSE2 1
#endif
#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// a few threads that share out the lines of a picture. they sleep in between
class crew {
public:
  crew() {
    int n=std::clamp((int)std::thread::hardware_concurrency()/2,1,4);
    for (int i=1;i<n;i++) th_.emplace_back([this]{work();});
  }
  ~crew() {
    {std::lock_guard<std::mutex> l(mu_); end_=true;}
    go_.notify_all();
    for (auto& t:th_) t.join();
  }
  // f(from,to) for parts of from..to-1, each starting an even number of lines in; returns when all are done
  void lines(int from,int to,const std::function<void(int,int)>& f) {
    int n=(int)th_.size()+1;
    if (n==1||to-from<64) {f(from,to); return;}
    int step=((to-from)/(n*2)+2)&~1;         // more parts than threads: a slow one holds up less
    {
      std::lock_guard<std::mutex> l(mu_);
      f_=&f; at_=from; to_=to; step_=step; busy_=0; turn_++;
    }
    go_.notify_all();
    std::unique_lock<std::mutex> l(mu_);
    part(l);
    done_.wait(l,[&]{return busy_==0;});
    f_=nullptr;
  }
private:
  void part(std::unique_lock<std::mutex>& l) {
    while (f_&&at_<to_) {
      int a=at_,b=std::min(to_,at_+step_);
      at_=b; busy_++;
      const auto* f=f_;
      l.unlock(); (*f)(a,b); l.lock();
      if (--busy_==0&&at_>=to_) done_.notify_all();
    }
  }
  void work() {
    std::unique_lock<std::mutex> l(mu_);
    uint64_t seen=0;
    while (!end_) {
      go_.wait(l,[&]{return end_||turn_!=seen;});
      seen=turn_;
      part(l);
    }
  }
  std::vector<std::thread> th_;
  std::mutex mu_;
  std::condition_variable go_,done_;
  const std::function<void(int,int)>* f_=nullptr;
  int at_=0,to_=0,step_=0,busy_=0;
  uint64_t turn_=0;
  bool end_=false;
};

// bgrx picture -> nv12, bt.709 limited range (what browsers assume for hd video). lines from..to-1,
// from is even
inline void to_nv12(const uint8_t* px,size_t stride,int w,int h,uint8_t* nv12,int from,int to) {
  uint8_t* yp=nv12;
  uint8_t* uv=yp+(size_t)w*h;
  to=std::min(h,(to+1)&~1);
  for (int y=from;y<to;y++) {
    const uint8_t* p=px+(size_t)y*stride;
    uint8_t* o=yp+(size_t)y*w;
    int x=0;
#ifdef CI_SSE2
    const __m128i z=_mm_setzero_si128(),ky=_mm_set_epi16(0,47,157,16,0,47,157,16),rd=_mm_set1_epi32(128+(16<<8));
    auto four=[&](const uint8_t* q) {         // 4 pixels -> 4 sums, 32 bit
      __m128i v=_mm_loadu_si128((const __m128i*)q);
      __m128i a=_mm_madd_epi16(_mm_unpacklo_epi8(v,z),ky),b=_mm_madd_epi16(_mm_unpackhi_epi8(v,z),ky);
      __m128i e=_mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(a),_mm_castsi128_ps(b),0x88));
      __m128i f=_mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(a),_mm_castsi128_ps(b),0xDD));
      return _mm_srli_epi32(_mm_add_epi32(_mm_add_epi32(e,f),rd),8);
    };
    for (;x+16<=w;x+=16) {
      const uint8_t* q=p+4*x;
      _mm_storeu_si128((__m128i*)(o+x),_mm_packus_epi16(_mm_packs_epi32(four(q),four(q+16)),_mm_packs_epi32(four(q+32),four(q+48))));
    }
#endif
    for (;x<w;x++) o[x]=(uint8_t)(((16*p[4*x]+157*p[4*x+1]+47*p[4*x+2]+128)>>8)+16);
  }
  for (int y=from;y<to;y+=2) {
    const uint8_t* a=px+(size_t)y*stride;
    const uint8_t* c=a+stride;
    uint8_t* o=uv+(size_t)(y/2)*w;
    int x=0;
#ifdef CI_SSE2
    const __m128i z=_mm_setzero_si128();
    const __m128i ku=_mm_set_epi16(0,-26,-86,112,0,-26,-86,112),kv=_mm_set_epi16(0,112,-102,-10,0,112,-102,-10);
    const __m128i rd=_mm_set1_epi32(512+(128<<10));
    auto two=[&](int i) {                     // 4x2 pixels -> u v u v, 32 bit
      __m128i s=_mm_loadu_si128((const __m128i*)(a+i)),t=_mm_loadu_si128((const __m128i*)(c+i));
      __m128i l=_mm_add_epi16(_mm_unpacklo_epi8(s,z),_mm_unpacklo_epi8(t,z));
      __m128i h=_mm_add_epi16(_mm_unpackhi_epi8(s,z),_mm_unpackhi_epi8(t,z));
      __m128i m=_mm_add_epi16(_mm_unpacklo_epi64(l,h),_mm_unpackhi_epi64(l,h));
      __m128i u=_mm_madd_epi16(m,ku),v=_mm_madd_epi16(m,kv);      // bg ra bg ra
      __m128i e=_mm_unpacklo_epi32(u,v),f=_mm_unpackhi_epi32(u,v);   // bg bg' ra ra' per pair
      __m128i r=_mm_add_epi32(_mm_unpacklo_epi64(e,f),_mm_unpackhi_epi64(e,f));
      return _mm_srai_epi32(_mm_add_epi32(r,rd),10);
    };
    for (;x+8<=w/2;x+=8)
      _mm_storeu_si128((__m128i*)(o+2*x),_mm_packus_epi16(_mm_packs_epi32(two(8*x),two(8*x+16)),_mm_packs_epi32(two(8*x+32),two(8*x+48))));
#endif
    for (;x<w/2;x++) {
      int b=a[8*x]+a[8*x+4]+c[8*x]+c[8*x+4];
      int g=a[8*x+1]+a[8*x+5]+c[8*x+1]+c[8*x+5];
      int r=a[8*x+2]+a[8*x+6]+c[8*x+2]+c[8*x+6];
      o[2*x]=(uint8_t)(((112*b-86*g-26*r+512)>>10)+128);
      o[2*x+1]=(uint8_t)(((112*r-102*g-10*b+512)>>10)+128);
    }
  }
}
