#pragma once
// files from the dashboard to the computers (README "Sending files"). the server tells an agent
// which files are meant for it ({"type":"files","list":[{f,name,size,sha}]}, always all of them),
// the agent asks for one piece after the other ({"type":"file_get",f,at}) and says how it ended
// ({"type":"file_done",f,ok,why,name}). a piece is binary: "F", the file's id, where it belongs
// (8 bytes, big-endian), the bytes
#include <cstdint>
#include <string>

namespace fp {
constexpr size_t FID=16,HDR=1+FID+8;
constexpr size_t PIECE=256*1024;
constexpr uint64_t MAX_FILE=2ull*1024*1024*1024;

inline std::string pack(const std::string&f,uint64_t at,const std::string&d) {
  std::string s; s.reserve(HDR+d.size()); s+='F'; s+=f;
  for (int i=7;i>=0;i--) s+=(char)(at>>(8*i)&0xff);
  return s+=d;
}
inline bool unpack(const std::string&s,std::string&f,uint64_t&at) {
  if (s.size()<HDR||s[0]!='F') return false;
  f=s.substr(1,FID); at=0;
  for (size_t i=0;i<8;i++) at=at<<8|(unsigned char)s[1+FID+i];
  return true;
}
// a file name that is only a name, on every system. "" when nothing is left of it
inline std::string safe_name(const std::string&n) {
  std::string o;
  const size_t cut=n.find_last_of("/\\");
  for (size_t i=cut==std::string::npos?0:cut+1;i<n.size();i++) {
    const unsigned char c=(unsigned char)n[i];
    // signs that turn the writing direction round hide what a file really is ("exe.fdp")
    if (c==0xE2&&i+2<n.size()) {
      const unsigned char a=(unsigned char)n[i+1],b=(unsigned char)n[i+2];
      if ((a==0x80&&((b>=0xAA&&b<=0xAE)||b==0x8E||b==0x8F))||(a==0x81&&b>=0xA6&&b<=0xA9)) {i+=2; continue;}
    }
    if (c<0x20||c==0x7f) continue;
    o+=std::string("<>:\"|?*").find((char)c)==std::string::npos?(char)c:'_';
  }
  while (!o.empty()&&(o[0]=='.'||o[0]==' ')) o.erase(0,1);       // not hidden
  if (o.size()>180) {                        // the ending stays, and no character is cut in half
    const size_t d=o.rfind('.');
    const std::string end=d!=std::string::npos&&o.size()-d<=20?o.substr(d):"";
    size_t k=180-end.size();
    while (k>0&&((unsigned char)o[k]&0xC0)==0x80) k--;
    o=o.substr(0,k)+end;
  }
  while (!o.empty()&&(o.back()=='.'||o.back()==' ')) o.pop_back();
  std::string b=o.substr(0,o.find('.'));      // names windows keeps for devices
  for (char&c:b) if (c>='a'&&c<='z') c=(char)(c-32);
  while (!b.empty()&&b.back()==' ') b.pop_back();
  const bool dev=b=="CON"||b=="PRN"||b=="AUX"||b=="NUL"||b=="CONIN$"||b=="CONOUT$"||(b.size()==4&&(b.rfind("COM",0)==0||b.rfind("LPT",0)==0)&&b[3]>='0'&&b[3]<='9');
  return dev?"_"+o:o;
}
}
