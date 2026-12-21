#pragma once
#include <cstdint>
#include <string>
// the teacher's screen in a window on the students' computers (README "Showing your screen").
// the browser sends jpeg pictures to the server, which passes the newest one on to every
// computer that has shown the one before
//
// server -> agent, text:  {"type":"show","on":true|false}
//                binary:  'H', the picture's number (4 bytes, high first), the jpeg
// agent -> server, text:  {"type":"show_state","st":"on"|"closed"|"fail","why":""}
//                         {"type":"show_ack","n":number}: shown, or given up for a newer one
namespace shp {
constexpr char TAG='H';
constexpr size_t HDR=5,MAX_JPG=3u*1024*1024;
constexpr int MAX_SIDE=4096;                 // pixels
inline bool jpg_ok(const char*p,size_t n) {return n>=4&&n<=MAX_JPG&&(uint8_t)p[0]==0xFF&&(uint8_t)p[1]==0xD8;}
inline std::string pack(uint32_t n,const std::string&jpg) {
  std::string s; s.reserve(HDR+jpg.size());
  s+=TAG;
  for (int i=24;i>=0;i-=8) s+=(char)(n>>i);
  return s+=jpg;
}
inline bool unpack(const std::string&b,uint32_t&n) {
  if (b.size()<=HDR||b[0]!=TAG||!jpg_ok(b.data()+HDR,b.size()-HDR)) return false;
  n=0;
  for (int i=1;i<=4;i++) n=n<<8|(uint8_t)b[i];
  return true;
}
}
