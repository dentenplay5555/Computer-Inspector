#include "docker.hpp"
#include "docker_make.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif
using json=nlohmann::json;
using ms=std::chrono::milliseconds;
using sclock=std::chrono::steady_clock;
using namespace dk;

namespace {
constexpr size_t MAX=16*1024*1024;           // an answer
constexpr size_t MAX_LOG=512*1024;           // of a log, from its end

// ---- one request, one connection, read until the other side closes it
#ifdef _WIN32
const wchar_t*const PIPES[]={L"\\\\.\\pipe\\docker_engine",L"\\\\.\\pipe\\podman-machine-default"};
const wchar_t*place() {
  for (auto p:PIPES) if (WaitNamedPipeW(p,1)||GetLastError()==ERROR_SEM_TIMEOUT) return p;
  return nullptr;
}
std::string talk(const std::string&req,std::string&got,int wait,const eater&eat,const std::atomic<bool>*stop) {
  const wchar_t*p=place();
  for (int i=0;i<6&&!p;i++) {Sleep(60); p=place();}    // between two connections there may be none for a moment
  if (!p) return "no docker";
  HANDLE h=INVALID_HANDLE_VALUE;
  // identification only: a program that made a pipe of this name cannot act with our rights
  for (int i=0;i<20&&h==INVALID_HANDLE_VALUE;i++) {
    h=CreateFileW(p,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
    if (h==INVALID_HANDLE_VALUE) {if (GetLastError()!=ERROR_PIPE_BUSY) return GetLastError()==ERROR_ACCESS_DENIED?"no permission":"no docker"; Sleep(100);}
  }
  if (h==INVALID_HANDLE_VALUE) return "it does not answer";
  HANDLE ev=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  const auto end=sclock::now()+ms(wait);
  // false: over, or too late
  auto io=[&](bool out,char*b,DWORD n,DWORD&did,bool&late){
    OVERLAPPED o{}; o.hEvent=ev; ResetEvent(ev); did=0;
    if (!(out?WriteFile(h,b,n,nullptr,&o):ReadFile(h,b,n,nullptr,&o))&&GetLastError()!=ERROR_IO_PENDING) return false;
    DWORD w=WAIT_TIMEOUT;
    do {const auto left=std::chrono::duration_cast<ms>(end-sclock::now()).count(); w=WaitForSingleObject(ev,left>0?(DWORD)std::min<long long>(left,300):0);} while (w==WAIT_TIMEOUT&&sclock::now()<end&&!(stop&&*stop));
    if (w!=WAIT_OBJECT_0) {CancelIoEx(h,&o); GetOverlappedResult(h,&o,&did,TRUE); late=true; return false;}
    return GetOverlappedResult(h,&o,&did,FALSE)&&did>0;
  };
  bool late=false; DWORD n=0; std::vector<char> b(65536);
  std::string r=req;
  bool ok=io(true,&r[0],(DWORD)r.size(),n,late)&&n==r.size();
  if (ok) while (got.size()<MAX&&io(false,b.data(),(DWORD)b.size(),n,late)) {got.append(b.data(),n); if (eat) eat(got);}
  CloseHandle(h); CloseHandle(ev);
  return late?"it does not answer":ok?"":"it does not answer";
}
#else
std::string place() {
  std::vector<std::string> v;
  // the test's own, only for one who is not root: nothing around a service decides where it goes
  if (const char*t=std::getenv("CI_DOCKER_SOCK");t&&geteuid()!=0) v.push_back(t);
  else v={"/var/run/docker.sock","/run/docker.sock","/run/podman/podman.sock"};
  for (auto&p:v) {struct stat s{}; if (stat(p.c_str(),&s)==0&&S_ISSOCK(s.st_mode)) return p;}
  return "";
}
std::string talk(const std::string&req,std::string&got,int wait,const eater&eat,const std::atomic<bool>*stop) {
  const std::string p=place();
  sockaddr_un a{}; a.sun_family=AF_UNIX;
  if (p.empty()) return "no docker";
  if (p.size()>=sizeof a.sun_path) return "no docker";
  std::memcpy(a.sun_path,p.c_str(),p.size()+1);
  const int s=socket(AF_UNIX,SOCK_STREAM,0);
  if (s<0) return "it does not answer";
  if (connect(s,(sockaddr*)&a,sizeof a)!=0) {const int e=errno; close(s); return e==EACCES||e==EPERM?"no permission":"it is not running";}
  const auto end=sclock::now()+ms(wait);
  auto ready=[&](short what){
    while (true) {
      const auto left=std::chrono::duration_cast<ms>(end-sclock::now()).count();
      if (left<=0||(stop&&*stop)) return false;
      pollfd f{s,what,0};
      const int r=poll(&f,1,(int)std::min<long long>(left,300));
      if (r>0) return true;
      if (r<0&&errno!=EINTR) return false;
    }
  };
  std::string why;
  for (size_t at=0;at<req.size()&&why.empty();) {
    if (!ready(POLLOUT)) {why="it does not answer"; break;}
    const ssize_t n=write(s,req.data()+at,req.size()-at);
    if (n>0) at+=(size_t)n; else if (errno!=EINTR) why="it does not answer";
  }
  char b[65536];
  while (why.empty()&&got.size()<MAX) {
    if (!ready(POLLIN)) {why="it does not answer"; break;}
    const ssize_t n=read(s,b,sizeof b);
    if (n<0&&errno==EINTR) continue;
    if (n<=0) break;
    got.append(b,(size_t)n); if (eat) eat(got);
  }
  close(s);
  return why;
}
#endif

std::string low(std::string s) {for (char&c:s) if (c>='A'&&c<='Z') c+=32; return s;}
std::string cut(std::string s,size_t n) {return s.size()>n?s.substr(0,n):s;}
}
namespace dk {
ans ask(const char*how,const std::string&path,int wait,const std::string&body,const eater&eat,const std::atomic<bool>*stop) {
  std::string got; ans a;
  // 1.0 when it is read as it comes: then it is not in chunks
  a.why=talk(std::string(how)+" "+path+(eat?" HTTP/1.0":" HTTP/1.1")+"\r\nHost: docker\r\nConnection: close\r\n"+(body.empty()?"":"Content-Type: application/json\r\n")+"Content-Length: "+std::to_string(body.size())+"\r\n\r\n"+body,got,wait,eat,stop);
  if (!a.why.empty()) return a;
  const size_t e=got.find("\r\n\r\n");
  if (e==std::string::npos||got.compare(0,5,"HTTP/")!=0||got.size()<12) {a.why="it does not answer"; return a;}
  a.st=std::atoi(got.c_str()+9);
  if (low(got.substr(0,e)).find("transfer-encoding: chunked")==std::string::npos) a.body=got.substr(e+4);
  else for (size_t at=e+4;at<got.size();) {
    const size_t nl=got.find("\r\n",at);
    if (nl==std::string::npos) break;
    const size_t n=std::strtoull(got.c_str()+at,nullptr,16);
    if (!n||n>got.size()-nl-2) {if (n) a.body.append(got,nl+2,std::string::npos); break;}
    a.body.append(got,nl+2,n); at=nl+2+n+2;
  }
  if (a.st>=400) {
    const json j=json::parse(a.body,nullptr,false);
    a.why=j.is_object()&&j.contains("message")&&j["message"].is_string()?cut(j["message"].get<std::string>(),300):"error "+std::to_string(a.st);
    if (a.st==404&&path.rfind("/containers/",0)==0&&path.rfind("/containers/create",0)!=0) a.why="unknown container";
  }
  return a;
}
// what is missing or of another kind is empty: docker, docker desktop and podman differ a little
json at(const json&j,std::initializer_list<const char*> k) {
  const json*p=&j;
  for (auto x:k) {if (!p->is_object()||!p->contains(x)) return {}; p=&(*p)[x];}
  return *p;
}
std::string str(const json&j) {return j.is_string()?j.get<std::string>():"";}
double num(const json&j) {return j.is_number()?j.get<double>():0;}
std::string enc(const std::string&s) {
  static const char*H="0123456789ABCDEF"; std::string o;
  for (unsigned char c:s) if ((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.') o+=(char)c; else {o+='%'; o+=H[c>>4]; o+=H[c&15];}
  return o;
}
std::string sock() {
#ifdef _WIN32
  return "npipe:////./pipe/docker_engine";
#else
  return "unix://"+place();
#endif
}
bool good_id(const std::string&s) {return s.size()>=12&&s.size()<=64&&s.find_first_not_of("0123456789abcdef")==std::string::npos;}
// a name with its tag or digest, or an id. never "..": it goes into a path
bool good_image(const std::string&s) {
  if (s.empty()||s.size()>255||!((s[0]>='a'&&s[0]<='z')||(s[0]>='A'&&s[0]<='Z')||(s[0]>='0'&&s[0]<='9'))||s.find("..")!=std::string::npos||s.find("//")!=std::string::npos) return false;
  for (char c:s) if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||(c&&std::strchr("._-/:@",c)))) return false;
  return true;
}
}
namespace {
std::string name_of(const json&c) {
  const json n=at(c,{"Names"});
  std::string s=n.is_array()&&!n.empty()?str(n[0]):"";
  return s.empty()?str(at(c,{"Id"})).substr(0,12):s[0]=='/'?s.substr(1):s;
}
json no(const std::string&w) {return {{"ok",false},{"why",w}};}

json lists(bool brief) {
  const ans c=ask("GET","/containers/json?all=1",15000);
  if (!c.why.empty()) return no(c.why);
  const json cs=json::parse(c.body,nullptr,false);
  if (!cs.is_array()) return no("it does not answer");
  json r={{"ok",true},{"make",true},{"compose",compose_here()},{"containers",json::array()},{"images",json::array()},{"volumes",json::array()},{"networks",json::array()}};
  std::map<std::string,int> vol,net,img;     // used by how many containers
  for (auto&x:cs) {
    if (!x.is_object()||r["containers"].size()>=500) continue;
    json ports=json::array(),nets=json::array(),vs=json::array();
    std::map<std::string,int> once;
    if (const json p=at(x,{"Ports"});p.is_array()) for (auto&q:p) {
      const int in=(int)num(at(q,{"PrivatePort"})),out=(int)num(at(q,{"PublicPort"}));
      const std::string s=(out?std::to_string(out)+":":"")+std::to_string(in)+"/"+str(at(q,{"Type"}));
      if (in&&!once[s]++&&ports.size()<20) ports.push_back(s);          // docker lists ipv4 and ipv6 apart
    }
    if (const json n=at(x,{"NetworkSettings","Networks"});n.is_object()) for (auto&[k,v]:n.items()) {net[k]++; if (nets.size()<20) nets.push_back(k);}
    if (const json m=at(x,{"Mounts"});m.is_array()) for (auto&q:m) if (str(at(q,{"Type"}))=="volume") {const std::string v=str(at(q,{"Name"})); vol[v]++; if (vs.size()<20) vs.push_back(cut(v,200));}
    img[str(at(x,{"ImageID"}))]++;
    r["containers"].push_back({{"id",str(at(x,{"Id"}))},{"name",cut(name_of(x),200)},{"image",cut(str(at(x,{"Image"})),200)},{"state",str(at(x,{"State"}))},{"status",cut(str(at(x,{"Status"})),100)},
      {"at",num(at(x,{"Created"}))},{"ports",ports},{"nets",nets},{"vols",vs},{"project",cut(str(at(x,{"Labels","com.docker.compose.project"})),200)},{"service",cut(str(at(x,{"Labels","com.docker.compose.service"})),200)}});
  }
  auto get=[](const char*p){const ans a=ask("GET",p,15000); return a.why.empty()?json::parse(a.body,nullptr,false):json();};
  r["version"]=cut(str(at(get("/version"),{"Version"})),60);
  if (brief) {for (auto k:{"images","volumes","networks"}) r.erase(k); return r;}
  if (const json v=get("/images/json");v.is_array()) for (auto&x:v) {
    if (!x.is_object()||r["images"].size()>=500) continue;
    json tags=json::array();
    if (const json t=at(x,{"RepoTags"});t.is_array()) for (auto&q:t) if (q.is_string()&&q!="<none>:<none>"&&tags.size()<10) tags.push_back(q);
    const std::string id=str(at(x,{"Id"}));
    r["images"].push_back({{"id",cut(id.rfind("sha256:",0)==0?id.substr(7):id,12)},{"tags",tags},{"size",num(at(x,{"Size"}))},{"at",num(at(x,{"Created"}))},{"used",img[id]}});
  }
  if (const json v=at(get("/volumes"),{"Volumes"});v.is_array()) for (auto&x:v) if (x.is_object()&&r["volumes"].size()<500) {
    const std::string n=str(at(x,{"Name"}));
    r["volumes"].push_back({{"name",cut(n,200)},{"driver",str(at(x,{"Driver"}))},{"path",cut(str(at(x,{"Mountpoint"})),300)},{"project",cut(str(at(x,{"Labels","com.docker.compose.project"})),200)},{"used",vol[n]}});
  }
  if (const json v=get("/networks");v.is_array()) for (auto&x:v) if (x.is_object()&&r["networks"].size()<500) {
    const std::string n=str(at(x,{"Name"})); json sub=json::array();
    if (const json c2=at(x,{"IPAM","Config"});c2.is_array()) for (auto&q:c2) if (const std::string s=str(at(q,{"Subnet"}));!s.empty()&&sub.size()<5) sub.push_back(s);
    r["networks"].push_back({{"name",cut(n,200)},{"driver",str(at(x,{"Driver"}))},{"scope",str(at(x,{"Scope"}))},{"subnets",sub},{"inside",at(x,{"Internal"})==true},{"used",net[n]}});
  }
  return r;
}

// docker counts from the container's start: the share of the processor is what came between two looks
struct look {double cpu=0,sys=0,rx=0,tx=0; sclock::time_point at;};
json stats() {
  static std::map<std::string,look> before;  // only the filer's thread comes here
  const ans c=ask("GET","/containers/json");
  if (!c.why.empty()) return no(c.why);
  const json cs=json::parse(c.body,nullptr,false);
  json l=json::array(); std::map<std::string,look> next;
  const auto until=sclock::now()+ms(8000);
  if (cs.is_array()) for (auto&x:cs) {
    const std::string id=str(at(x,{"Id"}));
    if (!good_id(id)||l.size()>=100||sclock::now()>until) continue;
    const ans a=ask("GET","/containers/"+id+"/stats?stream=false&one-shot=true",4000);
    const json s=a.why.empty()?json::parse(a.body,nullptr,false):json();
    if (!s.is_object()) continue;
    look n; n.at=sclock::now();
    n.cpu=num(at(s,{"cpu_stats","cpu_usage","total_usage"})); n.sys=num(at(s,{"cpu_stats","system_cpu_usage"}));
    if (const json v=at(s,{"networks"});v.is_object()) for (auto&[k,q]:v.items()) {n.rx+=num(at(q,{"rx_bytes"})); n.tx+=num(at(q,{"tx_bytes"}));}
    double cores=num(at(s,{"cpu_stats","online_cpus"}));
    if (cores<1) if (const json v=at(s,{"cpu_stats","cpu_usage","percpu_usage"});v.is_array()) cores=(double)v.size();
    // memory without the files it has only read, as `docker stats` shows it
    double mem=num(at(s,{"memory_stats","usage"})),file=num(at(s,{"memory_stats","stats","inactive_file"}));
    if (!file) file=num(at(s,{"memory_stats","stats","total_inactive_file"}));
    if (!mem) mem=num(at(s,{"memory_stats","privateworkingset"}));      // windows containers
    if (file<mem) mem-=file;
    json o={{"id",id},{"mem",mem},{"limit",num(at(s,{"memory_stats","limit"}))},{"pids",num(at(s,{"pids_stats","current"}))}};
    if (auto b=before.find(id);b!=before.end()) {
      const double sec=std::chrono::duration<double>(n.at-b->second.at).count();
      if (n.sys>b->second.sys&&n.cpu>=b->second.cpu) o["cpu"]=(n.cpu-b->second.cpu)/(n.sys-b->second.sys)*std::max(cores,1.)*100;
      if (sec>.2&&n.rx>=b->second.rx&&n.tx>=b->second.tx) {o["rx"]=(n.rx-b->second.rx)/sec; o["tx"]=(n.tx-b->second.tx)/sec;}
    }
    next[id]=n; l.push_back(o);
  }
  before=next;
  return {{"ok",true},{"list",l}};
}

json logs(const std::string&id,int lines) {
  const ans i=ask("GET","/containers/"+id+"/json");
  if (!i.why.empty()) return no(i.why);
  const json in=json::parse(i.body,nullptr,false);
  const ans a=ask("GET","/containers/"+id+"/logs?stdout=1&stderr=1&timestamps=1&tail="+std::to_string(std::min(std::max(lines,10),5000)),15000);
  if (!a.why.empty()) return no(a.why);
  std::string t;
  if (at(in,{"Config","Tty"})==true) t=a.body;
  else for (size_t p=0;p+8<=a.body.size();) {          // each piece: which stream, 000, its length
    const unsigned char*h=(const unsigned char*)a.body.data()+p;
    const size_t n=(size_t)h[4]<<24|(size_t)h[5]<<16|(size_t)h[6]<<8|h[7];
    t.append(a.body,p+8,n); p+=8+n;
  }
  const bool more=t.size()>MAX_LOG;
  if (more) {t=t.substr(t.size()-MAX_LOG); const size_t nl=t.find('\n'); if (nl!=std::string::npos) t=t.substr(nl+1);}
  return {{"ok",true},{"log",t},{"cut",more}};
}
// volumes: its data too. one that another container uses stays, and is named in the answer
json remove_one(const std::string&id,bool volumes) {
  std::vector<std::string> v;
  if (volumes) {
    const ans i=ask("GET","/containers/"+id+"/json"); if (!i.why.empty()) return no(i.why);
    if (const json m=at(json::parse(i.body,nullptr,false),{"Mounts"});m.is_array()) for (auto&q:m) if (str(at(q,{"Type"}))=="volume") v.push_back(str(at(q,{"Name"})));
  }
  const ans a=ask("DELETE","/containers/"+id+"?force=1"+(volumes?"&v=1":""),40000);
  std::cout<<"Container "<<id.substr(0,12)<<": deleted"<<(a.why.empty()?"":": did not work: "+a.why)<<std::endl;
  if (!a.why.empty()) return no(a.why);
  json kept=json::array();
  for (auto&n:v) if (!n.empty()) if (const ans x=ask("DELETE","/volumes/"+enc(n),20000);!x.why.empty()&&x.st!=404) kept.push_back(n);
  return {{"ok",true},{"kept",kept}};
}
}

bool docker_here() {
#ifdef _WIN32
  return place()!=nullptr;
#else
  return !place().empty();
#endif
}
json docker_op(const std::string&op,const json&m) {
  if (op=="docker") return lists(at(m,{"brief"})==true);
  if (op=="docker_stats") return stats();
  if (op=="docker_image") {
    // docker refuses while a container uses it
    const std::string i=str(at(m,{"image"})); if (!good_image(i)) return no("unknown image");
    const ans a=ask("DELETE","/images/"+i,60000); std::cout<<"Image "<<i<<" removed"<<(a.why.empty()?"":": did not work: "+a.why)<<std::endl;
    return a.why.empty()?json{{"ok",true}}:no(a.st==404?"unknown image":a.why);
  }
  const std::string id=str(at(m,{"c"})),what=str(at(m,{"what"}));
  if (!good_id(id)) return no("unknown container");
  if (op=="docker_log") return logs(id,(int)num(at(m,{"lines"})));
  if (op=="docker_do"&&what=="remove") return remove_one(id,at(m,{"volumes"})==true);
  if (op!="docker_do"||(what!="start"&&what!="stop"&&what!="restart")) return no("unknown action");
  // 10 seconds to end by itself, as docker does without being told
  const ans a=ask("POST","/containers/"+id+"/"+what+(what=="start"?"":"?t=10"),40000);
  std::cout<<"Container "<<id.substr(0,12)<<": "<<what<<(a.why.empty()?"":" did not work: "+a.why)<<std::endl;
  return a.why.empty()?json{{"ok",true}}:no(a.why);
}
