#include "outnet.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <iphlpapi.h>
#include <icmpapi.h>
using sock=SOCKET;
static void shut(sock s) {closesocket(s);}
static int err() {return WSAGetLastError();}
static bool later(int e) {return e==WSAEWOULDBLOCK||e==WSAEINPROGRESS;}
#define poll WSAPoll
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
using sock=int;
static const sock INVALID_SOCKET=-1;
static void shut(sock s) {::close(s);}
static int err() {return errno;}
static bool later(int e) {return e==EAGAIN||e==EWOULDBLOCK||e==EINPROGRESS||e==EINTR;}
#endif
using clk=std::chrono::steady_clock;

namespace {
int since(clk::time_point t) {return (int)std::chrono::duration_cast<std::chrono::milliseconds>(clk::now()-t).count();}
std::string say(int e) {
#ifdef _WIN32
  return e==WSAECONNREFUSED?"refused":e==WSAETIMEDOUT?"timeout":e==WSAENETUNREACH||e==WSAEHOSTUNREACH?"no route":"closed";
#else
  return e==ECONNREFUSED?"refused":e==ETIMEDOUT?"timeout":e==ENETUNREACH||e==EHOSTUNREACH||e==EHOSTDOWN||e==ENETDOWN?"no route":"closed";
#endif
}
bool soft(sock s) {
#ifdef _WIN32
  u_long on=1; return ioctlsocket(s,FIONBIO,&on)==0;
#else
  fcntl(s,F_SETFD,FD_CLOEXEC); return fcntl(s,F_SETFL,fcntl(s,F_GETFL)|O_NONBLOCK)==0;
#endif
}
bool ready(sock s,short what,clk::time_point end) {
  while (true) {
    const int left=-since(end); if (left<=0) return false;
    pollfd f{}; f.fd=s; f.events=what;
    const int r=poll(&f,1,std::min(left,1000));
    if (r>0) return true;
  }
}
struct found {std::vector<addrinfo> v; addrinfo*all=nullptr; ~found() {if (all) freeaddrinfo(all);}};
bool look(const std::string&host,int port,int kind,found&f) {
  addrinfo h{}; h.ai_family=AF_UNSPEC; h.ai_socktype=kind;
  if (getaddrinfo(host.c_str(),std::to_string(port).c_str(),&h,&f.all)!=0) return false;
  for (addrinfo*a=f.all;a;a=a->ai_next) f.v.push_back(*a);
  std::stable_sort(f.v.begin(),f.v.end(),[](const addrinfo&a,const addrinfo&b){return (a.ai_family==AF_INET)>(b.ai_family==AF_INET);});
  return !f.v.empty();
}
// what this system trusts. windows is asked itself, see check()
#ifndef _WIN32
mbedtls_x509_crt*roots() {
  static mbedtls_x509_crt c; static std::once_flag once;
  std::call_once(once,[]{
    mbedtls_x509_crt_init(&c);
    for (auto p:{"/etc/ssl/certs/ca-certificates.crt","/etc/pki/tls/certs/ca-bundle.crt","/etc/ssl/ca-bundle.pem","/etc/ssl/cert.pem"})
      if (std::ifstream(p).good()&&mbedtls_x509_crt_parse_file(&c,p)>=0&&c.raw.p) break;
  });
  return &c;
}
std::string flags(uint32_t f) {
  if (f&MBEDTLS_X509_BADCERT_EXPIRED) return "certificate expired";
  if (f&MBEDTLS_X509_BADCERT_CN_MISMATCH) return "certificate for another name";
  if (f&MBEDTLS_X509_BADCERT_FUTURE) return "certificate not valid yet";
  return "certificate not trusted";
}
#else
// windows fetches authorities it does not have yet, and knows the school's own
std::string win_check(const mbedtls_x509_crt*c,const std::string&host) {
  if (!c) return "certificate not trusted";
  HCERTSTORE st=CertOpenStore(CERT_STORE_PROV_MEMORY,0,0,0,nullptr);
  PCCERT_CONTEXT first=nullptr;
  for (const mbedtls_x509_crt*x=c;x;x=x->next) CertAddEncodedCertificateToStore(st,X509_ASN_ENCODING,x->raw.p,(DWORD)x->raw.len,CERT_STORE_ADD_ALWAYS,x==c?&first:nullptr);
  std::string r="certificate not trusted";
  CERT_CHAIN_PARA para{}; para.cbSize=sizeof para; PCCERT_CHAIN_CONTEXT chain=nullptr;
  if (first&&CertGetCertificateChain(nullptr,first,nullptr,st,&para,0,nullptr,&chain)) {
    std::wstring w(host.begin(),host.end());
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl{}; ssl.cbSize=sizeof ssl; ssl.dwAuthType=AUTHTYPE_SERVER; ssl.pwszServerName=&w[0];
    CERT_CHAIN_POLICY_PARA pol{}; pol.cbSize=sizeof pol; pol.pvExtraPolicyPara=&ssl;
    CERT_CHAIN_POLICY_STATUS res{}; res.cbSize=sizeof res;
    if (CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL,chain,&pol,&res)) r=res.dwError==0?"":res.dwError==(DWORD)CERT_E_EXPIRED?"certificate expired":res.dwError==(DWORD)CERT_E_CN_NO_MATCH?"certificate for another name":r;
    CertFreeCertificateChain(chain);
  }
  if (first) CertFreeCertificateContext(first);
  CertCloseStore(st,0);
  return r;
}
#endif
}

namespace outnet {
struct line::in {
  sock s=INVALID_SOCKET; clk::time_point end; std::string why; bool on=false,made=false;
  mbedtls_ssl_context ssl; mbedtls_ssl_config conf; mbedtls_entropy_context ent; mbedtls_ctr_drbg_context rng;
  static int out(void*c,const unsigned char*b,size_t n) {
    in*x=(in*)c;
#ifdef MSG_NOSIGNAL
    const auto r=::send(x->s,(const char*)b,(int)n,MSG_NOSIGNAL);
#else
    const auto r=::send(x->s,(const char*)b,(int)n,0);
#endif
    return r>=0?(int)r:later(err())?MBEDTLS_ERR_SSL_WANT_WRITE:MBEDTLS_ERR_NET_SEND_FAILED;
  }
  static int inp(void*c,unsigned char*b,size_t n) {
    in*x=(in*)c; const auto r=::recv(x->s,(char*)b,(int)n,0);
    return r>=0?(int)r:later(err())?MBEDTLS_ERR_SSL_WANT_READ:MBEDTLS_ERR_NET_RECV_FAILED;
  }
  // after "want": true to try again
  bool wait(int r) {
    if (r!=MBEDTLS_ERR_SSL_WANT_READ&&r!=MBEDTLS_ERR_SSL_WANT_WRITE) return r==MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET;
    if (ready(s,r==MBEDTLS_ERR_SSL_WANT_READ?POLLIN:POLLOUT,end)) return true;
    why="timeout"; return false;
  }
};
line::line(int ms):p_(std::make_unique<in>()) {p_->end=clk::now()+std::chrono::milliseconds(ms);}
line::~line() {
  if (p_->on) mbedtls_ssl_close_notify(&p_->ssl);
  if (p_->made) {mbedtls_ssl_free(&p_->ssl); mbedtls_ssl_config_free(&p_->conf); mbedtls_ctr_drbg_free(&p_->rng); mbedtls_entropy_free(&p_->ent);}
  if (p_->s!=INVALID_SOCKET) shut(p_->s);
}
bool line::secure() const {return p_->on;}
const std::string&line::why() const {return p_->why;}
bool line::open(const std::string&host,int port) {
  found f;
  if (!look(host,port,SOCK_STREAM,f)) {p_->why="no such name"; return false;}
  size_t left=std::min<size_t>(f.v.size(),4);
  for (size_t i=0;i<f.v.size()&&left;i++,left--) {
    const addrinfo&a=f.v[i];
    const sock s=::socket(a.ai_family,SOCK_STREAM,0);
    if (s==INVALID_SOCKET) {p_->why="no route"; continue;}
#ifdef SO_NOSIGPIPE
    int one=1; setsockopt(s,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof one);
#endif
    soft(s);
    if (::connect(s,a.ai_addr,(socklen_t)a.ai_addrlen)!=0&&!later(err())) {p_->why=say(err()); shut(s); continue;}
    // each address has its share of the time
    if (!ready(s,POLLOUT,clk::now()+std::chrono::milliseconds(std::max(1,-since(p_->end)/(int)left)))) {p_->why="timeout"; shut(s); continue;}
    int e=0; socklen_t n=sizeof e; getsockopt(s,SOL_SOCKET,SO_ERROR,(char*)&e,&n);
    if (e) {p_->why=say(e); shut(s); continue;}
    p_->s=s; p_->why.clear(); return true;
  }
  return false;
}
std::string line::fp() const {
  const mbedtls_x509_crt*c=p_->made?mbedtls_ssl_get_peer_cert(&p_->ssl):nullptr; if (!c) return "";
  unsigned char h[32]; mbedtls_sha256(c->raw.p,c->raw.len,h,0);
  std::string s; for (unsigned char b:h) {s+="0123456789abcdef"[b>>4]; s+="0123456789abcdef"[b&15];} return s;
}
bool line::tls(const std::string&host,const trust&t) {
  in&x=*p_;
  mbedtls_ssl_init(&x.ssl); mbedtls_ssl_config_init(&x.conf); mbedtls_entropy_init(&x.ent); mbedtls_ctr_drbg_init(&x.rng); x.made=true;
  if (mbedtls_ctr_drbg_seed(&x.rng,mbedtls_entropy_func,&x.ent,nullptr,0)!=0||mbedtls_ssl_config_defaults(&x.conf,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)!=0) {x.why="tls"; return false;}
  mbedtls_ssl_conf_rng(&x.conf,mbedtls_ctr_drbg_random,&x.rng);
#ifdef _WIN32
  mbedtls_ssl_conf_authmode(&x.conf,MBEDTLS_SSL_VERIFY_NONE);       // looked at below, before anything is sent
#else
  mbedtls_ssl_conf_ca_chain(&x.conf,roots(),nullptr);
  mbedtls_ssl_conf_authmode(&x.conf,MBEDTLS_SSL_VERIFY_OPTIONAL);
#endif
  if (mbedtls_ssl_setup(&x.ssl,&x.conf)!=0||mbedtls_ssl_set_hostname(&x.ssl,host.c_str())!=0) {x.why="tls"; return false;}
  mbedtls_ssl_set_bio(&x.ssl,&x,in::out,in::inp,nullptr);
  int r;
  while ((r=mbedtls_ssl_handshake(&x.ssl))!=0) if (!x.wait(r)) {if (x.why.empty()) x.why=r==MBEDTLS_ERR_SSL_CONN_EOF||r==MBEDTLS_ERR_NET_CONN_RESET?"closed":"tls"; return false;}
  if (!t.any&&(t.fp.size()<32||fp().compare(0,t.fp.size(),t.fp)!=0)) {
#ifdef _WIN32
    x.why=win_check(mbedtls_ssl_get_peer_cert(&x.ssl),host);
#else
    if (const uint32_t f=mbedtls_ssl_get_verify_result(&x.ssl)) x.why=flags(f);
#endif
    if (!x.why.empty()) return false;
  }
  x.on=true; return true;
}
bool line::put(const std::string&s) {
  for (size_t at=0;at<s.size();) {
    const int r=p_->on?mbedtls_ssl_write(&p_->ssl,(const unsigned char*)s.data()+at,s.size()-at):in::out(p_.get(),(const unsigned char*)s.data()+at,s.size()-at);
    if (r>0) at+=(size_t)r; else if (!p_->wait(r)) {if (p_->why.empty()) p_->why="closed"; return false;}
  }
  return true;
}
bool line::get(std::string&more) {
  unsigned char b[16384];
  while (true) {
    const int r=p_->on?mbedtls_ssl_read(&p_->ssl,b,sizeof b):in::inp(p_.get(),b,sizeof b);
    if (r>0) {more.append((const char*)b,(size_t)r); return true;}
    if (r==0||r==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY||r==MBEDTLS_ERR_SSL_CONN_EOF) return false;
    if (!p_->wait(r)) {if (p_->why.empty()) p_->why="closed"; return false;}
  }
}

bool host_ok(const std::string&s) {
  return !s.empty()&&s.size()<=253&&s[0]!='-'&&s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_:")==std::string::npos;
}
bool split(const std::string&u,bool&tls,std::string&host,int&port,std::string&path) {
  if (u.size()>2000) return false;
  for (unsigned char c:u) if (c<=0x20||c>=0x7f) return false;
  size_t a; if (u.rfind("https://",0)==0) {tls=true; a=8;} else if (u.rfind("http://",0)==0) {tls=false; a=7;} else return false;
  const size_t e=std::min(u.find_first_of("/?#",a),u.size()); std::string h=u.substr(a,e-a);
  path=u.substr(e); if (const size_t x=path.find('#');x!=std::string::npos) path=path.substr(0,x);
  if (path.empty()||path[0]!='/') path="/"+path;
  port=tls?443:80; if (h.find('@')!=std::string::npos) return false;
  size_t c=std::string::npos;
  if (!h.empty()&&h[0]=='[') {const size_t b=h.find(']'); if (b==std::string::npos) return false; if (b+1<h.size()) {if (h[b+1]!=':') return false; c=b+1;} host=h.substr(1,b-1);}
  else {c=h.find(':'); host=h.substr(0,c);}
  if (c!=std::string::npos) {const std::string p=h.substr(c+1); if (p.empty()||p.size()>5||p.find_first_not_of("0123456789")!=std::string::npos) return false; port=std::stoi(p);}
  return host_ok(host)&&port>0&&port<65536;
}
ans http(const std::string&how,const std::string&url,const heads&h,const std::string&body,int wait,const trust&t,size_t most) {
  ans a; bool tls; std::string host,path; int port; const auto from=clk::now();
  if (!split(url,tls,host,port,path)) {a.why="bad address"; return a;}
  line l(wait); std::string got;
  const bool v6=host.find(':')!=std::string::npos;
  std::string q=how+" "+path+" HTTP/1.1\r\nHost: "+(v6?"["+host+"]":host)+(port==(tls?443:80)?"":":"+std::to_string(port))+"\r\nUser-Agent: monitor/1.0\r\nAccept: */*\r\nConnection: close\r\n";
  for (auto&[k,x]:h) if (x.find_first_of("\r\n")==std::string::npos) q+=k+": "+x+"\r\n";
  if (how!="GET"&&how!="HEAD") q+="Content-Length: "+std::to_string(body.size())+"\r\n";
  if (!l.open(host,port)||(tls&&!l.tls(host,t))||!l.put(q+"\r\n"+body)) {a.why=l.why(); a.ms=since(from); return a;}
  size_t e=std::string::npos; bool more=true;
  while (e==std::string::npos&&more&&got.size()<most) {more=l.get(got); if (!a.ms) a.ms=std::max(1,since(from)); e=got.find("\r\n\r\n");}
  if (e==std::string::npos||got.size()<12||got.compare(0,5,"HTTP/")!=0) {a.why=l.why().empty()?"bad answer":l.why(); return a;}
  a.st=std::atoi(got.c_str()+9); a.head=got.substr(0,e); std::string low=a.head; for (char&c:low) if (c>='A'&&c<='Z') c+=32;
  size_t len=std::string::npos; if (const size_t p=low.find("\r\ncontent-length:");p!=std::string::npos) len=(size_t)std::strtoull(low.c_str()+p+17,nullptr,10);
  const bool parts=low.find("\r\ntransfer-encoding: chunked")!=std::string::npos;
  auto whole=[&]{return parts?got.compare(got.size()>=5?got.size()-5:0,5,"0\r\n\r\n")==0:len!=std::string::npos&&got.size()-e-4>=len;};
  while (more&&!whole()&&got.size()<most) more=l.get(got);
  if (!parts) a.body=got.substr(e+4);
  else for (size_t at=e+4;at<got.size();) {
    const size_t nl=got.find("\r\n",at); if (nl==std::string::npos) break;
    const size_t n=(size_t)std::strtoull(got.c_str()+at,nullptr,16); if (!n) break;
    a.body.append(got,nl+2,n); if (n>got.size()-nl-2) break; at=nl+2+n+2;
  }
  return a;
}
ans tcp(const std::string&host,int port,int wait) {
  ans a; const auto from=clk::now(); line l(wait); if (!l.open(host,port)) a.why=l.why(); a.ms=std::max(1,since(from)); return a;
}
ans ping(const std::string&host,int wait) {
  ans a; found f; const auto end=clk::now()+std::chrono::milliseconds(wait);
  if (!look(host,0,SOCK_DGRAM,f)) {a.why="no such name"; return a;}
  if (f.v[0].ai_family!=AF_INET) {a.why="only IPv4"; return a;}
  const sockaddr_in to=*(const sockaddr_in*)f.v[0].ai_addr;
#ifdef _WIN32
  HANDLE h=IcmpCreateFile(); if (h==INVALID_HANDLE_VALUE) {a.why="not allowed"; return a;}
  char d[32]={0},o[sizeof(ICMP_ECHO_REPLY)+64]; a.why="timeout";
  for (int i=0;i<3&&!a.why.empty();i++) {
    const auto from=clk::now(); if (IcmpSendEcho(h,to.sin_addr.s_addr,d,sizeof d,nullptr,o,sizeof o,(DWORD)std::max(300,wait/3))&&((ICMP_ECHO_REPLY*)o)->Status==IP_SUCCESS) {a.why.clear(); a.ms=std::max(1,since(from));}
  }
  IcmpCloseHandle(h); (void)end;
#else
  const sock s=::socket(AF_INET,SOCK_DGRAM,IPPROTO_ICMP); if (s<0) {a.why="not allowed"; return a;}
  soft(s); a.why="timeout"; static std::atomic<int> no{1};
  for (int i=0;i<3&&!a.why.empty();i++) {
    const uint16_t seq=(uint16_t)no++; unsigned char p[24]={8,0,0,0,0x43,0x49,(unsigned char)(seq>>8),(unsigned char)seq};
    uint32_t sum=0; for (int k=0;k<24;k+=2) sum+=(uint32_t)p[k]<<8|p[k+1]; while (sum>>16) sum=(sum&0xffff)+(sum>>16); sum=~sum; p[2]=(unsigned char)(sum>>8); p[3]=(unsigned char)sum;
    const auto from=clk::now(),until=std::min(end,from+std::chrono::milliseconds(std::max(300,wait/3)));
    if (::sendto(s,p,sizeof p,0,(const sockaddr*)&to,sizeof to)<0) {a.why=say(err()); break;}
    while (ready(s,POLLIN,until)) {
      unsigned char b[512]; const ssize_t n=::recv(s,b,sizeof b,0); if (n<8) continue;
      const size_t at=(b[0]>>4)==4&&n>=28?(size_t)(b[0]&15)*4:0;      // macos puts the ip header in front
      if (b[at]==0&&(b[at+6]<<8|b[at+7])==seq) {a.why.clear(); a.ms=std::max(1,since(from)); break;}
    }
  }
  shut(s);
#endif
  return a;
}
ans dns(const std::string&name,const std::string&server,int wait) {
  ans a; const auto from=clk::now();
  auto add=[&](const std::string&s){if ((" "+a.body+" ").find(" "+s+" ")==std::string::npos) a.body+=(a.body.empty()?"":" ")+s;};
  if (server.empty()) {
    found f; if (!look(name,0,SOCK_STREAM,f)) {a.why="no such name"; a.ms=since(from); return a;}
    a.ms=std::max(1,since(from));
    for (auto&x:f.v) {char b[64]=""; getnameinfo(x.ai_addr,(socklen_t)x.ai_addrlen,b,sizeof b,nullptr,0,NI_NUMERICHOST); if (*b) add(b);}
    return a;
  }
  found f; if (!look(server,53,SOCK_DGRAM,f)) {a.why="no such name"; return a;}
  const sock s=::socket(f.v[0].ai_family,SOCK_DGRAM,0); if (s==INVALID_SOCKET) {a.why="no route"; return a;}
  soft(s); ::connect(s,f.v[0].ai_addr,(socklen_t)f.v[0].ai_addrlen);
  static std::atomic<unsigned> no{(unsigned)clk::now().time_since_epoch().count()}; const unsigned id=(no+=7919)&0xffff;
  std::string q; q+=(char)(id>>8); q+=(char)id; q+=std::string("\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00",10);
  for (size_t p=0;p<name.size();) {size_t d=std::min(name.find('.',p),name.size()); if (d>p&&d-p<64) {q+=(char)(d-p); q+=name.substr(p,d-p);} p=d+1;}
  q+=std::string("\0\0\1\0\1",5); a.why="timeout"; const auto end=from+std::chrono::milliseconds(wait);
  for (int i=0;i<2&&a.why=="timeout";i++) {
    ::send(s,q.data(),(int)q.size(),0);
    while (ready(s,POLLIN,std::min(end,clk::now()+std::chrono::milliseconds(wait/2)))) {
      unsigned char b[1500]; const int n=(int)::recv(s,(char*)b,sizeof b,0);
      if (n<0) {a.why=say(err()); break;}
      if (n<12||(unsigned)(b[0]<<8|b[1])!=id||!(b[2]&0x80)) continue;
      a.ms=std::max(1,since(from)); a.why=(b[3]&15)==3?"no such name":(b[3]&15)?"refused":"";
      size_t p=q.size(); const int k=b[6]<<8|b[7];
      for (int r=0;r<k&&a.why.empty();r++) {
        while (p<(size_t)n&&b[p]&&b[p]<0xc0) p+=b[p]+1u;
        p+=p<(size_t)n&&b[p]>=0xc0?2:1; if (p+10>(size_t)n) break;
        const int type=b[p]<<8|b[p+1],len=b[p+8]<<8|b[p+9]; p+=10; if (p+(size_t)len>(size_t)n) break;
        if (type==1&&len==4) add(std::to_string(b[p])+"."+std::to_string(b[p+1])+"."+std::to_string(b[p+2])+"."+std::to_string(b[p+3])); p+=(size_t)len;
      }
      if (a.why.empty()&&a.body.empty()) a.why="no such name";
      break;
    }
  }
  shut(s); if (!a.ms) a.ms=since(from);
  return a;
}
}
