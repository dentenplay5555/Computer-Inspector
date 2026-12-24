#include "client.hpp"
#include "common/keys.hpp"
#include "server/outnet.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#endif
using json=nlohmann::json; namespace fs=std::filesystem;
namespace client {
static std::string env(const char*k) {const char*v=std::getenv(k); return v?v:"";}
static fs::path place_of() {
#ifdef _WIN32
  const wchar_t*a=_wgetenv(L"APPDATA"); return fs::path(a?a:L".")/"computer-inspector"/"cli.json";
#else
  const std::string x=env("XDG_CONFIG_HOME"); return (x.empty()?fs::path(env("HOME"))/".config":fs::path(x))/"computer-inspector"/"cli.json";
#endif
}
std::string file() {return place_of().u8string();}
std::string bare(const std::string&s) {std::string o; for (char c:s) {if (c=='-'||c==':'||c==' ') continue; if (c>='A'&&c<='F') c+=32; if (!((c>='0'&&c<='9')||(c>='a'&&c<='f'))) return ""; o+=c;} return o.size()>=32&&o.size()<=64?o:"";}
bool load(place&p,std::string&why) {
  std::ifstream i(place_of(),std::ios::binary); const json j=i?json::parse(i,nullptr,false):json(); auto s=[&](const char*k){return j.is_object()&&j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  p={s("server"),s("pin"),s("key")};
  if (const std::string u=env("CI_SERVER");!u.empty()&&u!=p.url) p={u,"",""};         // the key of one server is never sent to another one
  if (!env("CI_PIN").empty()) p.pin=bare(env("CI_PIN")); if (!env("CI_KEY").empty()) p.key=env("CI_KEY");
  if (p.url.empty()||p.key.empty()) {why="not connected to a server yet: inspector login https://<address>:8081"; return false;}
  return true;
}
bool save(const place&p) {
  const fs::path f=place_of(); std::error_code e; fs::create_directories(f.parent_path(),e);
  return write_secret_file(f.string(),json{{"server",p.url},{"pin",p.pin},{"key",p.key}}.dump(1)+"\n");
}
static std::string enc(const std::string&s) {static const char*H="0123456789ABCDEF"; std::string o; for (unsigned char c:s) if (std::isalnum(c)||c=='-'||c=='_'||c=='.') o+=(char)c; else {o+='%'; o+=H[c>>4]; o+=H[c&15];} return o;}
ans ask(const place&p,const std::string&name,const json&args,bool get) {
  bool tls=false; std::string host,path; int port=0; ans r;
  if (!outnet::split(p.url,tls,host,port,path)||!tls) {r.why="the server's address must be like https://192.168.1.10:8081"; return r;}      // a key never goes over an open line
  std::string u="https://"+(host.find(':')!=std::string::npos?"["+host+"]":host)+":"+std::to_string(port)+"/api/v1"+(name.empty()?"":"/"+enc(name)); char c='?';
  if (get&&args.is_object()) for (auto&[k,v]:args.items()) {u+=c+enc(k)+"="+enc(v.is_string()?v.get<std::string>():v.dump()); c='&';}
  outnet::heads h={{"Authorization","Bearer "+p.key}}; if (!get) h.push_back({"Content-Type","application/json"});
  outnet::trust t; t.fp=p.pin; const outnet::ans a=outnet::http(get?"GET":"POST",u,h,get?"":args.dump(-1,' ',false,json::error_handler_t::replace),70000,t,32u<<20);
  r.st=a.st; r.j=json::parse(a.body,nullptr,false);
  if (!a.st) {r.why=a.why.compare(0,11,"certificate")==0?"the server's certificate is not the one from the login ("+a.why+"). Sign in again only if the server was set up anew":"the server did not answer: "+a.why; return r;}
  if (a.st!=200) {auto s=[&](const char*k){return r.j.is_object()&&r.j.contains(k)&&r.j[k].is_string()?r.j[k].get<std::string>():std::string();}; r.why=s("error"); if (r.why.empty()||r.why=="failed") r.why=s("why").empty()?"failed ("+std::to_string(a.st)+")":s("why"); else if (!s("why").empty()) r.why+=": "+s("why");}
  else if (r.j.is_discarded()) r.why="the answer was not complete";
  return r;
}
std::string clean(const std::string&s,bool lines) {
  std::string o; for (size_t i=0;i<s.size();i++) {const unsigned char c=(unsigned char)s[i]; if (c==0xc2&&i+1<s.size()&&(unsigned char)s[i+1]<0xa0) {i++; continue;} if (c=='\n'||c=='\t') o+=lines?(char)c:' '; else if (c>=0x20&&c!=0x7f) o+=(char)c;} return o;
}
}
