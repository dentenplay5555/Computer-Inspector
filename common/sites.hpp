#pragma once
#include <algorithm>
#include <string>
#include <vector>
// websites in block lists (README "Blocked websites"). a rule is a domain in lower case without
// www., such as youtube.com, and covers every name under it too
namespace sites {
constexpr size_t MAX_LIST=200;

// "https://www.YouTube.com/watch?v=1" -> "youtube.com"
inline std::string norm(std::string s) {
  std::string o;
  for (char c:s) if ((unsigned char)c>0x20&&c!=0x7f) o+=c>='A'&&c<='Z'?(char)(c+32):c;
  size_t at=o.find("://");
  if (at!=std::string::npos) o=o.substr(at+3);
  o=o.substr(0,o.find_first_of("/?#"));
  if ((at=o.rfind('@'))!=std::string::npos) o=o.substr(at+1);
  o=o.substr(0,o.find(':'));
  while (!o.empty()&&o.back()=='.') o.pop_back();
  if (o.compare(0,2,"*.")==0) o=o.substr(2);
  if (o.compare(0,4,"www.")==0&&o.find('.',4)!=std::string::npos) o=o.substr(4);
  return o;
}
// both in lower case: youtube.com covers m.youtube.com, not notyoutube.com
inline bool match(const std::string&rule,const std::string&name) {
  if (name.size()==rule.size()) return name==rule;
  return name.size()>rule.size()&&name[name.size()-rule.size()-1]=='.'&&name.compare(name.size()-rule.size(),rule.size(),rule)==0;
}
// opens in focus mode too: names of the local network, and what systems and browsers use to find
// out whether there is internet at all (without it windows says there is none)
inline bool always(const std::string&name) {
  if (name.find('.')==std::string::npos) return true;
  for (const char*r:{"local","lan","home","internal","arpa","localhost","msftconnecttest.com","msftncsi.com","connectivitycheck.gstatic.com","detectportal.firefox.com",
    "captive.apple.com","time.windows.com","time.apple.com","pool.ntp.org"}) if (match(r,name)) return true;
  return false;
}
// why a rule cannot be used ("" when it can)
inline std::string bad_rule(const std::string&n) {
  if (n.empty()||n.size()>253) return "bad site";
  std::vector<std::string> part(1);
  for (char c:n) {
    if (c=='.') {part.emplace_back(); continue;}
    if (!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_')) return "bad site";
    part.back()+=c;
  }
  for (auto&p:part) if (p.empty()||p.size()>63) return "bad site";
  if (std::all_of(part.back().begin(),part.back().end(),[](char c){return c>='0'&&c<='9';})) return "bad site";   // an address: never looked up
  if (part.size()<2) return "site wide";
  // co.th and the like: everything below them belongs to someone else
  static const std::vector<std::string> second={"co","com","ac","go","gov","or","org","in","net","edu","mi"};
  if (part.size()==2&&part[1].size()==2&&std::find(second.begin(),second.end(),part[0])!=second.end()) return "site wide";
  return "";
}
}
