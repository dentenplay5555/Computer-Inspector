// the command line for the api (README "Command line"). it knows no operation itself: the server tells which there are
#include "client.hpp"
#include "common/build_mark.hpp"
#include "common/tlspin.hpp"
#include "server/outnet.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <ctime>
#include <iostream>
#include <set>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <io.h>
#include <shellapi.h>
#else
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <csignal>
#endif
using json=nlohmann::json; using client::clean;
namespace {
bool person() {
#ifdef _WIN32
  return _isatty(0)&&_isatty(2);
#else
  return isatty(0)&&isatty(2);
#endif
}
size_t width() {
#ifdef _WIN32
  CONSOLE_SCREEN_BUFFER_INFO b; return GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE),&b)?(size_t)(b.srWindow.Right-b.srWindow.Left):200;
#else
  winsize w{}; return ioctl(1,TIOCGWINSZ,&w)==0&&w.ws_col?w.ws_col:200;
#endif
}
std::string hidden(const char*q) {
  std::string s; std::cerr<<q<<std::flush;
#ifdef _WIN32
  HANDLE h=GetStdHandle(STD_INPUT_HANDLE); DWORD m=0; const bool t=GetConsoleMode(h,&m); if (t) SetConsoleMode(h,m&~ENABLE_ECHO_INPUT); std::getline(std::cin,s); if (t) SetConsoleMode(h,m);
#else
  termios o{}; const bool t=tcgetattr(0,&o)==0; if (t) {termios n=o; n.c_lflag&=~(tcflag_t)ECHO; tcsetattr(0,TCSANOW,&n);} std::getline(std::cin,s); if (t) tcsetattr(0,TCSANOW,&o);
#endif
  if (person()) std::cerr<<"\n"; while (!s.empty()&&(s.back()=='\r'||s.back()==' ')) s.pop_back(); return s;
}
bool yes(const std::string&q) {std::cerr<<q<<" [y/N] "<<std::flush; std::string s; return std::getline(std::cin,s)&&(s=="y"||s=="Y"||s=="yes");}
// how many places a text takes: thai vowels and tones above and below take none
size_t wide(const std::string&s) {
  size_t n=0; for (size_t i=0;i<s.size();i++) {const unsigned char c=(unsigned char)s[i]; if ((c&0xc0)==0x80) continue; if (c==0xe0&&i+2<s.size()&&(unsigned char)s[i+1]==0xb8) {const unsigned char d=(unsigned char)s[i+2]; if (d==0xb1||(d>=0xb4&&d<=0xba)) continue;} if (c==0xe0&&i+2<s.size()&&(unsigned char)s[i+1]==0xb9) {const unsigned char d=(unsigned char)s[i+2]; if (d>=0x87&&d<=0x8e) continue;} n++;} return n;
}
std::string cut(std::string s,size_t n) {if (wide(s)<=n) return s; while (!s.empty()&&wide(s)>n-1) {while (!s.empty()&&((unsigned char)s.back()&0xc0)==0x80) s.pop_back(); if (!s.empty()) s.pop_back();} return s+"~";}
std::string plain(const json&v) {
  if (v.is_null()) return "-"; if (v.is_string()) return clean(v.get<std::string>()); if (v.is_boolean()) return v.get<bool>()?"yes":"no";
  if (v.is_number_integer()&&v.get<double>()>1.5e12&&v.get<double>()<4e12) {const time_t t=(time_t)(v.get<int64_t>()/1000); char b[32]; strftime(b,sizeof b,"%Y-%m-%d %H:%M",std::localtime(&t)); return b;}
  if (v.is_number_float()) {char b[32]; std::snprintf(b,sizeof b,"%.1f",v.get<double>()); return b;}
  if (v.is_array()) {if (std::all_of(v.begin(),v.end(),[](const json&x){return x.is_string();})) {std::string s; for (auto&x:v) s+=(s.empty()?"":", ")+clean(x.get<std::string>()); return s.empty()?"-":s;} return std::to_string(v.size());}
  return v.is_object()?"...":v.dump();
}
void table(const json&rows,const std::string&in) {
  static const std::vector<std::string> FIRST={"id","name","title","pc","status","st","state","kind","os","cpu","ram","disk","ip","t","by","what","on"};
  std::vector<std::string> cols; std::set<std::string> all; for (auto&r:rows) for (auto&[k,v]:r.items()) if (!v.is_object()&&!(v.is_array()&&!v.empty()&&!v[0].is_string())) all.insert(k);
  for (auto&k:FIRST) if (all.erase(k)) cols.push_back(k); for (auto&k:all) cols.push_back(k);
  const size_t most=width()-in.size(); size_t used=0; std::vector<size_t> w; std::vector<std::string> show;
  for (auto&k:cols) {size_t n=wide(k); bool any=false; for (auto&r:rows) if (r.contains(k)) {const std::string s=plain(r[k]); any|=s!="-"&&!s.empty(); n=std::max(n,wide(s));} n=std::min<size_t>(n,48); if (!any) continue; if (used+n>most&&!show.empty()) continue; used+=n+2; show.push_back(k); w.push_back(n);}
  auto line=[&](const std::function<std::string(const std::string&)>&f){std::string l=in; for (size_t i=0;i<show.size();i++) {const std::string s=cut(f(show[i]),w[i]); l+=s; if (i+1<show.size()) l+=std::string(w[i]-wide(s)+2,' ');} std::cout<<l<<"\n";};
  line([](const std::string&k){std::string s=k; for (char&c:s) c=(char)std::toupper((unsigned char)c); return s;}); for (auto&r:rows) line([&](const std::string&k){return r.contains(k)?plain(r[k]):std::string();});
}
bool is_table(const json&v) {return v.is_array()&&!v.empty()&&std::all_of(v.begin(),v.end(),[](const json&x){return x.is_object();});}
void tell(const json&v,const std::string&in="") {
  if (is_table(v)) return table(v,in);
  if (v.is_array()) {if (v.empty()) std::cout<<in<<"(nothing)\n"; for (auto&x:v) {if (x.is_structured()) std::cout<<in<<x.dump(-1,' ',false,json::error_handler_t::replace)<<"\n"; else std::cout<<in<<plain(x)<<"\n";} return;}
  if (!v.is_object()) {std::cout<<in<<plain(v)<<"\n"; return;}
  for (auto&[k,x]:v.items()) {
    if (x.is_string()&&x.get<std::string>().find('\n')!=std::string::npos) std::cout<<in<<clean(k)<<":\n"<<clean(x.get<std::string>(),true)<<"\n";
    else if (x.is_structured()&&!x.empty()&&!(x.is_array()&&x[0].is_string())) {std::cout<<in<<clean(k)<<":\n"; tell(x,in+"  ");}
    else std::cout<<in<<clean(k)<<": "<<(x.is_structured()&&x.empty()?"-":plain(x))<<"\n";
  }
}
int fail(const std::string&s,int code=1) {std::cerr<<"inspector: "<<clean(s)<<"\n"; return code;}
std::string how(const json&o) {
  std::string s="inspector "+o["name"].get<std::string>(); for (auto&a:o["args"]) {const std::string n=a["name"],t=a["type"]; std::string x="--"+n+(t=="boolean"&&!a["need"].get<bool>()?"":t=="list"?" <a,b>":a.contains("one")?" <...>":" <"+t+">"); s+=a["need"].get<bool>()?" "+x:" ["+x+"]";} return s;
}
void usage() {
  std::cout<<"Computer Inspector, from the command line\n\n"
    "  inspector login https://<address>:8081 [--pin <code>]   connect with an API key (Settings > API keys)\n"
    "  inspector logout                                        forget the key on this computer\n"
    "  inspector help [operation]                              what there is, and what this key may do\n"
    "  inspector <operation> [values] [--json] [--yes]         do it. --yes: without a question\n"
    "  inspector mcp [--allow-changes] [--allow-destructive]   server for AI agents, over stdin and stdout\n\n"
    "Values: --name value, or without names in the order that \"help\" shows; what is left over are computers.\n"
    "Examples: inspector computers; inspector history A-01 24h; inspector message --text \"5 minutes left\" A-01 A-02\n"
    "CI_SERVER, CI_PIN and CI_KEY replace what \"login\" saved.\n";
}
int login(const std::vector<std::string>&a) {
  client::place p; for (size_t i=1;i<a.size();i++) if (a[i]=="--pin"&&i+1<a.size()) {p.pin=client::bare(a[++i]); if (p.pin.empty()) return fail("--pin is not a code like 40d9-e899-...",2);} else if (p.url.empty()&&a[i][0]!='-') p.url=a[i]; else return fail("unknown "+a[i],2);
  if (p.url.find("://")==std::string::npos&&!p.url.empty()) p.url="https://"+p.url; bool tls=false; std::string host,path; int port=0;
  if (!outnet::split(p.url,tls,host,port,path)||!tls) return fail("needs the address, like https://192.168.1.10:8081",2);
  outnet::line l(10000); outnet::trust t; t.fp=p.pin; if (!l.open(host,port)) return fail("the server did not answer: "+l.why());
  if (!l.tls(host,t)) {
    if (!p.pin.empty()) return fail("this server has another certificate than --pin says. Do not go on unless it was set up anew");
    outnet::line m(10000); t.any=true; if (!m.open(host,port)||!m.tls(host,t)) return fail("no secure connection: "+m.why());
    const std::string f=fp_pin(m.fp()); if (!person()) return fail("the certificate is not known. Use --pin with the code from the dashboard",2);
    if (!yes("The server's code is "+f+"\nIs it the same as in the dashboard, under Settings > API keys?")) return fail("not connected"); p.pin=client::bare(f);
  }
  p.key=hidden("API key: "); if (p.key.empty()) return fail("no key",2);
  const client::ans r=client::ask(p,"",json(),true); if (!r.why.empty()) return fail(r.why); if (!client::save(p)) return fail("cannot save "+client::file());
  std::cout<<"Connected as key \""<<clean(r.j.value("key",""))<<"\" (role "<<clean(r.j.value("role",""))<<", may "<<clean(r.j.value("may",""))<<"). Saved in "<<client::file()<<"\n"; return 0;
}
int run(std::vector<std::string> a) {
  if (a.empty()||a[0]=="--help"||a[0]=="-h") {usage(); return a.empty()?2:0;}
  if (a[0]=="--build-info") {std::cout<<CI_MARK("inspector")<<"\n"; return 0;}
  if (a[0]=="login") return login(a);
  if (a[0]=="logout") {std::error_code e; std::filesystem::remove(std::filesystem::u8path(client::file()),e); if (e) return fail("cannot delete "+client::file()); std::cout<<"The key is deleted from this computer. To end it for good, delete it in the dashboard\n"; return 0;}
  client::place p; std::string why; const bool ok=client::load(p,why);
  if (a[0]=="help"&&!ok) {usage(); std::cout<<"\n"<<why<<"\n"; return 0;}
  if (!ok) return fail(why,2);
  if (a[0]=="mcp") {bool c=false,d=false; for (size_t i=1;i<a.size();i++) if (a[i]=="--allow-changes") c=true; else if (a[i]=="--allow-destructive") c=d=true; else return fail("unknown "+a[i],2); return mcp_main(p,c,d);}
  const client::ans l=client::ask(p,"",json(),true); if (!l.why.empty()) return fail(l.why); if (!l.j.is_object()||!l.j.contains("operations")) return fail("this server has no API yet");
  const json&ops=l.j["operations"]; auto find=[&](const std::string&n){return std::find_if(ops.begin(),ops.end(),[&](const json&o){return o["name"]==n;});};
  if (a[0]=="help") {
    if (a.size()>1) {const auto o=find(a[1]); if (o==ops.end()) return fail("no operation \""+a[1]+"\" for this key",2); std::cout<<clean((*o)["about"])<<"\n\n  "<<how(*o)<<"\n\n"; for (auto&x:(*o)["args"]) {std::cout<<"  --"<<x["name"].get<std::string>()<<"  "<<clean(x["about"])<<(x["need"].get<bool>()?" (needed)":""); if (x.contains("one")) std::cout<<": "<<plain(x["one"]); std::cout<<"\n";} return 0;}
    usage(); for (auto k:{"read","change","destroy"}) {bool first=true; for (auto&o:ops) if (o["kind"]==k) {if (first) std::cout<<"\n"<<(std::string(k)=="read"?"Looking":std::string(k)=="change"?"Changing":"Can destroy work, asks first")<<":\n"; first=false; const std::string n=o["name"]; std::cout<<"  "<<n<<std::string(n.size()<20?20-n.size():1,' ')<<clean(o["about"])<<"\n";}} return 0;
  }
  const auto o=find(a[0]); if (o==ops.end()) return fail("no operation \""+a[0]+"\" for this key. \"inspector help\" shows what there is",2);
  json in=json::object(); std::vector<std::string> rest; bool raw=false,sure=false,more=true; const json&args=(*o)["args"];
  auto split=[](const std::string&s){json v=json::array(); size_t b=0; while (b<=s.size()) {const size_t e=std::min(s.find(',',b),s.size()); if (e>b) v.push_back(s.substr(b,e-b)); b=e+1;} return v;};
  auto put=[&](const json&x,const std::string&v){
    const std::string n=x["name"],t=x["type"]; if (t=="integer") {char*e=nullptr; const long long k=std::strtoll(v.c_str(),&e,10); if (v.empty()||*e) return false; in[n]=k;}
    else if (t=="boolean") {if (v!="true"&&v!="false") return false; in[n]=v=="true";} else if (t=="list") {if (!in.contains(n)) in[n]=json::array(); for (auto&y:split(v)) in[n].push_back(y);} else in[n]=v; return true;
  };
  for (size_t i=1;i<a.size();i++) {
    if (!more||a[i].size()<2||a[i].compare(0,2,"--")!=0) {rest.push_back(a[i]); continue;}
    if (a[i]=="--") {more=false; continue;} if (a[i]=="--json") {raw=true; continue;} if (a[i]=="--yes") {sure=true; continue;}
    std::string n=a[i].substr(2),v; const size_t q=n.find('='); const bool eq=q!=std::string::npos; if (eq) {v=n.substr(q+1); n.resize(q);}
    const auto x=std::find_if(args.begin(),args.end(),[&](const json&y){return y["name"]==n;}); if (x==args.end()) return fail("unknown --"+n+". "+how(*o),2);
    if (!eq) {if ((*x)["type"]=="boolean"&&(i+1>=a.size()||(a[i+1]!="true"&&a[i+1]!="false"))) v="true"; else if (i+1<a.size()) v=a[++i]; else return fail("--"+n+" needs a value",2);}
    if (!put(*x,v)) return fail("--"+n+" must be of type "+(*x)["type"].get<std::string>(),2);
  }
  size_t r=0; for (auto&x:args) if (x["need"].get<bool>()&&!in.contains(x["name"].get<std::string>())&&r<rest.size()) if (!put(x,rest[r++])) return fail("\""+x["name"].get<std::string>()+"\" must be of type "+x["type"].get<std::string>(),2);
  if (r<rest.size()) {const auto x=std::find_if(args.begin(),args.end(),[](const json&y){return y["name"]=="ids";}); if (x==args.end()) return fail("too many values. "+how(*o),2); if (!in.contains("ids")) in["ids"]=json::array(); for (;r<rest.size();r++) in["ids"].push_back(rest[r]);}
  if ((*o)["kind"]=="destroy"&&!sure) {
    std::string s=clean((*o)["about"])+"\n"; for (auto&[k,v]:in.items()) s+="  "+k+": "+(v.is_array()?plain(v):plain(v))+"\n";
    if (!person()) return fail("this can destroy work. Add --yes to do it without a question",2); if (!yes(s+"Go on?")) return fail("not done");
  }
  const client::ans g=client::ask(p,a[0],in,(*o)["method"]=="GET"); if (raw&&g.st) {std::cout<<g.j.dump(2,' ',false,json::error_handler_t::replace)<<"\n"; return g.why.empty()&&!(g.j.is_object()&&g.j.contains("failed")&&g.j["failed"].is_array()&&!g.j["failed"].empty())?0:1;}
  if (!g.why.empty()) return fail(g.why);
  const bool part=g.j.is_object()&&g.j.contains("failed")&&g.j["failed"].is_array()&&!g.j["failed"].empty();      // some computers did not
  json v=g.j; if (v.is_object()) {v.erase("ok"); if (v.size()==1&&v.begin()->is_structured()) v=json(*v.begin());} if (v.is_object()&&v.empty()) std::cout<<"Done\n"; else tell(v); return part?1:0;
}
}
int main(int argc,char**argv) {
  std::vector<std::string> a;
#ifdef _WIN32
  WSADATA w; WSAStartup(MAKEWORD(2,2),&w); SetConsoleOutputCP(CP_UTF8); int n=0; LPWSTR*v=CommandLineToArgvW(GetCommandLineW(),&n);
  for (int i=1;i<n;i++) {std::string s((size_t)WideCharToMultiByte(CP_UTF8,0,v[i],-1,nullptr,0,nullptr,nullptr),0); WideCharToMultiByte(CP_UTF8,0,v[i],-1,&s[0],(int)s.size(),nullptr,nullptr); s.pop_back(); a.push_back(s);} (void)argc; (void)argv;
#else
  signal(SIGPIPE,SIG_IGN); a.assign(argv+1,argv+argc);
#endif
  if (!tls_global_init()) return fail("TLS could not be started"); return run(a);
}
