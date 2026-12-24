#include "webfilter.hpp"
#include "webca.hpp"
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
using sock=SOCKET;
static void shut(intptr_t s) {if (s!=-1) closesocket((SOCKET)s);}
static int wait_for(WSAPOLLFD*p,size_t n,int ms) {return WSAPoll(p,(ULONG)n,ms);}
using pfd=WSAPOLLFD;
constexpr int NOSIG=0;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
using sock=int;
static void shut(intptr_t s) {if (s!=-1) close((int)s);}
static int wait_for(pollfd*p,size_t n,int ms) {return poll(p,(nfds_t)n,ms);}
using pfd=pollfd;
#ifdef MSG_NOSIGNAL
constexpr int NOSIG=MSG_NOSIGNAL;
#else
constexpr int NOSIG=0;                       // macos: SO_NOSIGPIPE below
#endif
#endif

static int64_t tick_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
static void quiet(intptr_t s) {
#ifdef SO_NOSIGPIPE
  int on=1; setsockopt((sock)s,SOL_SOCKET,SO_NOSIGPIPE,(const char*)&on,sizeof on);
#else
  (void)s;
#endif
}
static void non_block(intptr_t s,bool on) {
#ifdef _WIN32
  u_long v=on; ioctlsocket((sock)s,FIONBIO,&v);
#else
  int f=fcntl((int)s,F_GETFL,0); fcntl((int)s,F_SETFL,on?f|O_NONBLOCK:f&~O_NONBLOCK);
#endif
}
static pfd want(intptr_t s,short ev) {pfd p{}; p.fd=(sock)s; p.events=ev; return p;}
static bool ready(intptr_t s,short ev,int64_t until) {
  const int64_t left=until-tick_ms();
  if (left<=0) return false;
  pfd p=want(s,ev);
  return wait_for(&p,1,(int)left)>0;
}
static intptr_t listen_on(int kind,int port,const std::string&ip="") {
  intptr_t s=(intptr_t)socket(AF_INET,kind,0);
  if (s==-1) return -1;
  int on=1;
#ifdef _WIN32
  setsockopt((sock)s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(const char*)&on,sizeof on);
#else
  if (kind==SOCK_STREAM) setsockopt((sock)s,SOL_SOCKET,SO_REUSEADDR,&on,sizeof on);
  fcntl((int)s,F_SETFD,FD_CLOEXEC);
#endif
  sockaddr_in a{};
  a.sin_family=AF_INET; a.sin_port=htons((uint16_t)port);   // every address, so a new one works too
  if (!ip.empty()&&inet_pton(AF_INET,ip.c_str(),&a.sin_addr)!=1) {shut(s); return -1;}
  if (bind((sock)s,(sockaddr*)&a,sizeof a)!=0||(kind==SOCK_STREAM&&listen((sock)s,32)!=0)) {shut(s); return -1;}
  non_block(s,true);
  return s;
}
static std::string text_ip(const sockaddr_in&a) {
  char b[INET_ADDRSTRLEN]="";
  inet_ntop(AF_INET,(void*)&a.sin_addr,b,sizeof b);
  return b;
}
// a socket of its own for each lookup: its port is random and only that server's replies get in
static intptr_t dial(const std::string&ip,int kind) {
  addrinfo h{},*r=nullptr;
  h.ai_family=AF_UNSPEC; h.ai_socktype=kind; h.ai_flags=AI_NUMERICHOST|AI_NUMERICSERV;
  if (getaddrinfo(ip.c_str(),"53",&h,&r)!=0||!r) return -1;
  intptr_t s=(intptr_t)socket(r->ai_family,kind,0);
  if (s!=-1) {
    non_block(s,true); quiet(s);
#ifndef _WIN32
    fcntl((int)s,F_SETFD,FD_CLOEXEC);
#endif
    const int c=connect((sock)s,r->ai_addr,(socklen_t)r->ai_addrlen);
#ifdef _WIN32
    const bool ok=c==0||WSAGetLastError()==WSAEWOULDBLOCK;
#else
    const bool ok=c==0||errno==EINPROGRESS;
#endif
    if (!ok) {shut(s); s=-1;}
  }
  freeaddrinfo(r);
  return s;
}
static bool send_all(intptr_t s,const std::string&d,int64_t until) {
  size_t at=0;
  while (at<d.size()) {
    if (!ready(s,POLLOUT,until)) return false;
    const int n=(int)send((sock)s,d.data()+at,(int)(d.size()-at),NOSIG);
    if (n<=0) return false;
    at+=(size_t)n;
  }
  return true;
}
static bool read_n(intptr_t s,std::string&d,size_t n,int64_t until) {
  d.clear();
  char b[4096];
  while (d.size()<n) {
    if (!ready(s,POLLIN,until)) return false;
    const int k=(int)recv((sock)s,b,(int)std::min(sizeof b,n-d.size()),0);
    if (k<=0) return false;
    d.append(b,(size_t)k);
  }
  return true;
}
static int u16(const std::string&s,size_t at) {return (unsigned char)s[at]<<8|(unsigned char)s[at+1];}
static void put16(std::string&s,size_t at,int v) {s[at]=(char)(v>>8); s[at+1]=(char)v;}
static std::string len16(size_t n) {std::string s(2,'\0'); put16(s,0,(int)n); return s;}
static bool lookup(const std::string&q,std::string&name,int&type,size_t&end) {
  // one question, as every client sends it: not an answer, a plain query
  if (q.size()<17||((unsigned char)q[2]&0xF8)!=0||u16(q,4)!=1) return false;
  name.clear();
  size_t i=12;
  while (i<q.size()&&q[i]) {
    const size_t n=(unsigned char)q[i];
    if (n>63||i+1+n>=q.size()||name.size()+n>254) return false;
    if (!name.empty()) name+='.';
    for (size_t k=0;k<n;k++) {const char c=q[i+1+k]; name+=c>='A'&&c<='Z'?(char)(c+32):c;}
    i+=n+1;
  }
  if (i+5>q.size()) return false;
  type=u16(q,i+1); end=i+5;
  return true;
}

bool is_ip(const std::string&s) {
  unsigned char b[16];
  return inet_pton(AF_INET,s.c_str(),b)==1||inet_pton(AF_INET6,s.c_str(),b)==1;
}
bool private_ip(const std::string&ip) {
  unsigned char b[4];
  if (inet_pton(AF_INET,ip.c_str(),b)!=1) return false;
  return b[0]==10||b[0]==127||(b[0]==172&&b[1]>=16&&b[1]<32)||(b[0]==192&&b[1]==168)||(b[0]==169&&b[1]==254)||(b[0]==100&&b[1]>=64&&b[1]<128);
}
std::vector<std::string> system_dns() {
  std::vector<std::string> v;
#ifdef _WIN32
  ULONG n=0;
  if (GetNetworkParams(nullptr,&n)!=ERROR_BUFFER_OVERFLOW) return v;
  std::string b(n,'\0');
  auto*f=reinterpret_cast<FIXED_INFO*>(&b[0]);
  if (GetNetworkParams(f,&n)!=NO_ERROR) return v;
  for (auto*a=&f->DnsServerList;a;a=a->Next) if (is_ip(a->IpAddress.String)&&std::string(a->IpAddress.String)!="0.0.0.0") v.push_back(a->IpAddress.String);
#else
  // the second one is systemd-resolved's: a vpn may have put only its own server in the first
  for (const char*file:{"/etc/resolv.conf","/run/systemd/resolve/resolv.conf"}) {
    std::ifstream f(file);
    std::string line;
    while (std::getline(f,line)) {
      std::istringstream s(line);
      std::string k,ip;
      if (s>>k>>ip&&k=="nameserver"&&is_ip(ip.substr(0,ip.find('%')))&&std::find(v.begin(),v.end(),ip)==v.end()) v.push_back(ip);
    }
  }
#endif
  return v;
}

// dns servers that stayed silent while a later one answered. after 3 times in a row they are
// asked last for 5 minutes, so that a dead one does not slow every lookup down
struct silence {int times=0; int64_t until=0;};
static std::mutex up_mu;
static std::map<std::string,silence> silent;
static void answered(const std::vector<std::string>&up,size_t by) {
  std::lock_guard<std::mutex> lock(up_mu);
  silent.erase(up[by]);
  for (size_t i=0;i<by;i++) {
    silence&x=silent[up[i]];
    if (++x.times>=3) {x.times=2; x.until=tick_ms()+300000;}    // then one more is enough
  }
}
std::vector<std::string> webfilter::upstream() const {
  if (!real_.empty()) return {real_};
  // looked up again now and then: the network may have changed
  static std::vector<std::string> v; static int64_t at=-1;
  std::lock_guard<std::mutex> lock(up_mu);
  if (at<0||tick_ms()-at>30000) {v=system_dns(); at=tick_ms();}
  std::vector<std::string> o;
  for (auto&x:v) if (x!=own_) o.push_back(x);       // never to itself
  std::stable_partition(o.begin(),o.end(),[](const std::string&x){auto i=silent.find(x); return i==silent.end()||i->second.until<tick_ms();});
  if (o.size()>4) o.resize(4);
  return o;
}
bool webfilter::start(const std::string&own,const std::string&real,std::string&err) {
  if (run_) return true;
  own_=own; real_=real;
  // systemd-resolved and the like have port 53 of 127.0.0.53: then only the lan address
  for (const std::string&at:{std::string(),own}) {
    if (udp_!=-1&&tcp_!=-1) break;
    for (auto*s:{&udp_,&tcp_}) {shut(*s); *s=-1;}
    udp_=listen_on(SOCK_DGRAM,53,at);
    tcp_=udp_==-1?-1:listen_on(SOCK_STREAM,53,at);
  }
  if (udp_==-1||tcp_==-1) {
    stop();
    err="port 53";
    return false;
  }
  http_=listen_on(SOCK_STREAM,80);
  https_=listen_on(SOCK_STREAM,443);         // without a certificate closed at once: the browser says so without waiting
  page_=http_!=-1;
  run_=true;
  a_=std::thread([this]{udp_loop();});
  b_=std::thread([this]{tcp_loop();});
  if (http_!=-1||https_!=-1) c_=std::thread([this]{page_loop();});
  return true;
}
void webfilter::stop() {
  run_=false;
  for (auto*t:{&a_,&b_,&c_}) if (t->joinable()) t->join();
  while (busy_>0||guests_>0) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  for (auto*s:{&udp_,&tcp_,&http_,&https_}) {shut(*s); *s=-1;}
}
std::string webfilter::refuse(const std::string&q,size_t end,int type,bool gone) const {
  std::string a=q.substr(0,end);
  a[2]=(char)(0x80|(q[2]&1)); a[3]=(char)(0x80|(gone?3:0));
  unsigned char ip[4];
  // without the page: nowhere, so the browser gives up at once
  const bool addr=!gone&&type==1&&inet_pton(AF_INET,page_&&!own_.empty()?own_.c_str():"0.0.0.0",ip)==1;
  put16(a,6,addr); put16(a,8,0); put16(a,10,0);
  // 10 s: a list that is turned off works again soon
  if (addr) {a+=std::string("\xC0\x0C\0\1\0\1\0\0\0\x0A\0\4",12); a.append((const char*)ip,4);}
  return a;
}
bool webfilter::look(const std::string&q,const std::string&ip,std::string&out,bool&done) {
  std::string name; int type=0; size_t end=0;
  done=true;
  if (!private_ip(ip)||!lookup(q,name,type,end)) return false;
  // these names ask whether the network filters dns: "does not exist" keeps firefox's own
  // secure dns and apple's private relay from going around it
  if (name=="use-application-dns.net"||name=="mask.icloud.com"||name=="mask-h2.icloud.com") {out=refuse(q,end,type,true); return true;}
  if (blocked&&blocked(ip,name)) {out=refuse(q,end,type,false); return true;}
  done=false;
  return true;
}
void webfilter::udp_loop() {
  struct ask {intptr_t s; sockaddr_in to; std::string q; int id; std::vector<std::string> up; size_t n; int64_t next,end;};
  std::vector<ask> open;
  std::mt19937 rnd{std::random_device{}()};
  std::string buf(65535,'\0');
  // to the next dns server; false when there is none left
  auto go=[&](ask&a) {
    shut(a.s); a.s=-1;
    while (a.n<a.up.size()) {
      a.s=dial(a.up[a.n++],SOCK_DGRAM);
      if (a.s==-1) continue;
      a.id=(int)(rnd()&0xFFFF);
      std::string q=a.q; put16(q,0,a.id);
      if (send((sock)a.s,q.data(),(int)q.size(),NOSIG)==(int)q.size()) {a.next=tick_ms()+1500; return true;}
      shut(a.s); a.s=-1;
    }
    return false;
  };
  auto fail=[&](const ask&a) {
    std::string name; int type; size_t end;
    if (!lookup(a.q,name,type,end)) return;
    std::string r=a.q.substr(0,end);
    r[2]=(char)(0x80|(r[2]&1)); r[3]=(char)0x82; put16(r,6,0); put16(r,8,0); put16(r,10,0);
    sendto((sock)udp_,r.data(),(int)r.size(),NOSIG,(const sockaddr*)&a.to,sizeof a.to);
  };
  while (run_) {
    std::vector<pfd> p{want(udp_,POLLIN)};
    for (auto&a:open) p.push_back(want(a.s,POLLIN));
    const int got=wait_for(p.data(),p.size(),open.empty()?200:50);
    if (got>0) for (size_t i=0;i<open.size();i++) {
      if (!p[i+1].revents) continue;
      ask&a=open[i];
      const int n=(int)recv((sock)a.s,&buf[0],(int)buf.size(),0);
      if (n<0) {if (!go(a)) {fail(a); a.end=0;} continue;}       // nobody listens there
      if (n<12||u16(buf,0)!=a.id||!((unsigned char)buf[2]&0x80)) continue;
      std::string r=buf.substr(0,(size_t)n);
      r[0]=a.q[0]; r[1]=a.q[1];
      answered(a.up,a.n-1);
      note(text_ip(a.to),a.q,r);
      sendto((sock)udp_,r.data(),n,NOSIG,(const sockaddr*)&a.to,sizeof a.to);
      a.end=0;
    }
    const int64_t now=tick_ms();
    for (auto&a:open) if (a.end&&now>=a.next) {if (now>=a.end||!go(a)) {fail(a); a.end=0;}}
    for (auto&a:open) if (!a.end) {shut(a.s); a.s=-1;}
    open.erase(std::remove_if(open.begin(),open.end(),[](const ask&a){return !a.end;}),open.end());
    if (got<=0||!p[0].revents) continue;
    for (int k=0;k<64;k++) {
      sockaddr_in from{}; socklen_t fl=sizeof from;
      const int n=(int)recvfrom((sock)udp_,&buf[0],(int)buf.size(),0,(sockaddr*)&from,&fl);
      if (n<=0) break;
      std::string q=buf.substr(0,(size_t)n),out; bool done;
      if (!look(q,text_ip(from),out,done)) continue;
      if (done) {sendto((sock)udp_,out.data(),(int)out.size(),NOSIG,(const sockaddr*)&from,fl); continue;}
      ask a{-1,from,q,0,upstream(),0,0,tick_ms()+4500};
      if (open.size()>=400||!go(a)) {fail(a); continue;}
      open.push_back(std::move(a));
    }
  }
  for (auto&a:open) shut(a.s);
}
// long answers come over tcp. few, so each gets a thread for a moment
void webfilter::tcp_loop() {
  while (run_) {
    pfd p=want(tcp_,POLLIN);
    if (wait_for(&p,1,200)<=0) continue;
    sockaddr_in from{}; socklen_t fl=sizeof from;
    const intptr_t s=(intptr_t)accept((sock)tcp_,(sockaddr*)&from,&fl);
    if (s==-1) continue;
    if (busy_>=32) {shut(s); continue;}
    busy_++;
    try {std::thread([this,s,from]{tcp_one(s,text_ip(from)); shut(s); busy_--;}).detach();}
    catch (const std::exception&) {shut(s); busy_--;}
  }
}
void webfilter::tcp_one(intptr_t s,std::string ip) {
  non_block(s,true); quiet(s);
  const int64_t until=tick_ms()+4000;
  std::string n,q,out; bool done;
  if (!read_n(s,n,2,until)||!read_n(s,q,(size_t)u16(n,0),until)||!look(q,ip,out,done)) return;
  const std::vector<std::string> up=done?std::vector<std::string>():upstream();
  for (size_t i=0;i<up.size();i++) {
    const intptr_t t=dial(up[i],SOCK_STREAM);
    if (t==-1) continue;
    const int64_t part=std::min(until,tick_ms()+2000);
    const bool ok=send_all(t,len16(q.size())+q,part)&&read_n(t,n,2,part)&&read_n(t,out,(size_t)u16(n,0),part);
    shut(t);
    if (ok) {answered(up,i); break;}
    out.clear();
  }
  if (!out.empty()&&!done) note(ip,q,out);
  if (!out.empty()) send_all(s,len16(out.size())+out,until);
}
// browsers keep an address as long as the answer says: at most 15 s, so that a list acts soon
void webfilter::note(const std::string&ip,const std::string&q,std::string&r) {
  std::string name; int type; size_t i;
  if (!lookup(q,name,type,i)||r.size()<i) return;
  const int64_t now=tick_ms();
  std::vector<std::string> v;
  for (int k=u16(r,6);k>0;k--) {
    while (i<r.size()&&r[i]&&((unsigned char)r[i]&0xC0)!=0xC0) i+=(unsigned char)r[i]+1;
    if (i>=r.size()) break;
    i+=r[i]?2:1;
    if (i+10>r.size()) break;
    const int t=u16(r,i),n=u16(r,i+8);
    if (i+10+(size_t)n>r.size()) break;
    if (u16(r,i+4)||u16(r,i+6)>15) {put16(r,i+4,0); put16(r,i+6,15);}
    char b[INET_ADDRSTRLEN];
    if (t==1&&n==4&&inet_ntop(AF_INET,(void*)(r.data()+i+10),b,sizeof b)) v.push_back(b);
    i+=10+(size_t)n;
  }
  if (v.empty()) return;
  std::lock_guard<std::mutex> lock(seen_mu_);
  if (seen_.size()>=1000&&!seen_.count(ip)) seen_.clear();
  auto&m=seen_[ip];
  if (m.size()>2000) for (auto x=m.begin();x!=m.end();) x=now-x->second>1200000?m.erase(x):std::next(x);
  if (m.size()>4000) m.clear();
  for (auto&a:v) m[{a,name}]=now;
}
std::vector<std::pair<std::string,std::string>> webfilter::seen(const std::string&ip) const {
  std::vector<std::pair<std::string,std::string>> o;
  std::lock_guard<std::mutex> lock(seen_mu_);
  auto i=seen_.find(ip);
  if (i!=seen_.end()) for (auto&[a,at]:i->second) if (tick_ms()-at<7200000) o.push_back(a);
  return o;
}
// what a blocked name leads to: a page. over https browsers only show it with a certificate they
// trust (webca), else the connection is closed and the agent tells the student
void webfilter::page_loop() {
  const std::string body="<!DOCTYPE html><html lang=\"th\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><title>เว็บไซต์นี้ถูกจำกัดสิทธิการเข้าถึง / Access restricted</title>"
    "<style>body{font:20px system-ui,sans-serif;display:grid;place-items:center;min-height:90vh;text-align:center;color-scheme:light dark}h1{font-size:30px;margin:0 0 8px}p{margin:0}</style>"
    "<main><h1>เว็บไซต์นี้ถูกจำกัดสิทธิการเข้าถึงโดยคุณครู</h1><p lang=\"en\">Access to this website has been restricted by your teacher.</p></main></html>";
  const std::string all="HTTP/1.1 403 Forbidden\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "+std::to_string(body.size())+"\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n"+body;
  while (run_) {
    std::vector<pfd> p;
    for (intptr_t l:{http_,https_}) if (l!=-1) p.push_back(want(l,POLLIN));
    if (wait_for(p.data(),p.size(),200)<=0) continue;
    for (intptr_t l:{http_,https_}) {
      if (l==-1) continue;
      sockaddr_in from{}; socklen_t fl=sizeof from;
      const intptr_t s=(intptr_t)accept((sock)l,(sockaddr*)&from,&fl);
      if (s==-1) continue;
      if (l==https_) {
        std::shared_ptr<webca> ca; {std::lock_guard<std::mutex> lock(ca_mu_); ca=ca_;}
        const std::string ip=text_ip(from);
        if (ca&&guests_<64&&private_ip(ip)) {
          non_block(s,true); quiet(s);
          guests_++;
          try {
            std::thread([this,s,ip,ca,all]{
              ca->serve(s,4000,[&](const std::string&n){return blocked&&blocked(ip,n);},all);
              shut(s); guests_--;
            }).detach();
            continue;
          } catch (const std::exception&) {guests_--;}
        }
      }
      if (l==http_) {
        non_block(s,true); quiet(s);
        const int64_t until=tick_ms()+500;
        char b[4096]; std::string rq;
        while (rq.size()<16384&&rq.find("\r\n\r\n")==std::string::npos&&ready(s,POLLIN,until)) {
          const int n=(int)recv((sock)s,b,sizeof b,0);
          if (n<=0) break;
          rq.append(b,(size_t)n);
        }
        if (rq.find("\r\n\r\n")!=std::string::npos) send_all(s,all,tick_ms()+500);
      }
      shut(s);
    }
  }
}
