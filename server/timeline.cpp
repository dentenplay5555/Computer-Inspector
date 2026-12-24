#include "timeline.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>

static std::string low(std::string s) {for (char&c:s) if (c>='A'&&c<='Z') c=(char)(c+32); return s;}
std::string tl_cat(const std::string&w) {
  static const struct {const char*start,*cat;} T[]={
    {"login","login"},{"logout","login"},{"password","login"},{"teacher password","login"},{"account ","login"},{"not allowed","login"},
    {"agent ","agent"},{"update ","agent"},{"helper of ","agent"},{"terminal ","term"},{"key of ","agent"},{"revoked ","agent"},{"new join key","agent"},
    {"watch ","view"},{"card previews","view"},{"full-resolution","view"},{"remote control","view"},{"drawing on ","view"},{"list of ","view"},
    {"message to ","control"},{"screen ","control"},{"software ","control"},{"software: ","control"},{"message from ","ask"},{"answer to ","ask"},{"messages ","ask"},{"poll ","ask"},{"class session ","ask"},{"report of the class ","ask"},{"hand raised","ask"},{"file from ","ask"},{"file ","control"},{"files: ","control"},{"service ","control"},{"wake-up ","control"},{"start of ","control"},{"quit of ","control"},{"forced quit of ","control"},{"lock ","control"},{"unlock ","control"},{"shutdown ","control"},{"reboot ","control"},{"schedule","control"},
    {"blocked on ","block"},{"focus ","block"},{"website ","block"},{"block list","block"}};
  for (auto&t:T) if (w.rfind(t.start,0)==0) return t.cat;
  return "setup";
}
bool tl_parse(const std::string&l,tl_entry&e) {
  if (l.size()<24||l[4]!='-'||l[10]!=' '||l[13]!=':'||l.compare(19,2,"  ")!=0) return false;
  const size_t a=l.find("  ",21);
  if (a==std::string::npos) return false;
  e=tl_entry{};
  e.time=l.substr(0,19); e.by=l.substr(21,a-21); e.what=l.substr(a+2);
  if (e.what.rfind("event ",0)==0) {         // "event <kind> <computer>: <more>"
    const size_t k=e.what.find(' ',6),c=k==std::string::npos?k:e.what.find(": ",k);
    if (c!=std::string::npos) {
      e.cat="pc"; e.ev=e.what.substr(6,k-6); e.pc=e.what.substr(k+1,c-k-1); e.what=e.what.substr(c+2);
      return true;
    }
  }
  e.cat=tl_cat(e.what);
  return true;
}
// id as a whole word in s: "PC-1" is not in "PC-10"
static bool names(const std::string&s,const std::string&id) {
  auto in=[](char c){return std::isalnum((unsigned char)c)||c=='-'||c=='_'||c=='.';};
  for (size_t p=s.find(id);p!=std::string::npos;p=s.find(id,p+1))
    if ((!p||!in(s[p-1]))&&(p+id.size()==s.size()||!in(s[p+id.size()]))) return true;
  return false;
}
std::vector<tl_entry> read_timeline(const std::string&file,const tl_query&q,uint64_t&next) {
  std::vector<tl_entry> out;
  next=0;
  std::ifstream f(file,std::ios::binary);
  if (!f) return out;
  f.seekg(0,std::ios::end);
  const uint64_t size=(uint64_t)std::max<std::streamoff>(0,f.tellg());
  uint64_t end=q.before&&q.before<size?q.before:size;
  const std::string text=low(q.text);
  constexpr uint64_t STEP=256*1024;
  std::string rest;                          // the start of a line whose beginning is not read yet
  uint64_t seen=0;
  while (end>0) {
    const uint64_t at=end>STEP?end-STEP:0;
    std::string b((size_t)(end-at),'\0');
    f.clear(); f.seekg((std::streamoff)at);
    if (!f.read(&b[0],(std::streamsize)b.size())) return out;
    seen+=b.size(); b+=rest; rest.clear();
    size_t stop=b.size();
    while (stop>0) {
      if (b[stop-1]=='\n') {stop--; continue;}
      const size_t nl=b.rfind('\n',stop-1),from=nl==std::string::npos?0:nl+1;
      if (!from&&at) {rest=b.substr(0,stop); break;}
      tl_entry e;
      if (tl_parse(b.substr(from,stop-from),e)&&q.plain) {
        if (e.cat=="login"||e.cat=="agent"||e.cat=="setup"||e.cat=="term") e.cat.clear();
        const size_t a=e.by.find(" (");        // "name (address)"
        e.by=a!=std::string::npos?e.by.substr(0,a):e.by=="server"?e.by:"";
      }
      if (!e.cat.empty()) {
        if (!q.day.empty()&&e.time.compare(0,10,q.day)<0) return out;      // older than that day
        if ((q.day.empty()||e.time.compare(0,10,q.day)==0)&&(q.cat.empty()||q.cat==e.cat)
            &&(q.pc.empty()||e.pc==q.pc||(e.pc.empty()&&names(e.what,q.pc)))
            &&(text.empty()||low(e.by+" "+e.ev+" "+e.pc+" "+e.what).find(text)!=std::string::npos)) {
          out.push_back(std::move(e));
          if (out.size()>=q.most) {next=at+from; return out;}
        }
      }
      stop=from;
    }
    end=at;
    if (rest.size()>STEP) rest.clear();      // not a log line
    if (end&&seen>=8*1024*1024) {next=end+rest.size(); return out;}
  }
  return out;
}
