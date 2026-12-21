#include "webca.hpp"
#include "common/tlspin.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/oid.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <sddl.h>
using sock_t=SOCKET;
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t=int;
#endif
namespace fs=std::filesystem;

namespace {
const char NAME[]="Computer Inspector blocked page";     // the guard knows it by this
constexpr int YEARS=2;
constexpr int64_t DAY=24*3600;
int64_t ticks() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
std::string stamp(int64_t t) {
  const std::time_t x=(std::time_t)t; std::tm u{};
#ifdef _WIN32
  gmtime_s(&u,&x);
#else
  gmtime_r(&x,&u);
#endif
  char b[32]; std::strftime(b,sizeof b,"%Y%m%d%H%M%S",&u);
  return b;
}
int64_t ms_of(const mbedtls_x509_time&t) {
  std::tm u{}; u.tm_year=t.year-1900; u.tm_mon=t.mon-1; u.tm_mday=t.day; u.tm_hour=t.hour; u.tm_min=t.min; u.tm_sec=t.sec;
#ifdef _WIN32
  return (int64_t)_mkgmtime(&u)*1000;
#else
  return (int64_t)timegm(&u)*1000;
#endif
}
struct random_t {
  mbedtls_entropy_context ent; mbedtls_ctr_drbg_context rng; bool ok;
  random_t() {
    mbedtls_entropy_init(&ent); mbedtls_ctr_drbg_init(&rng);
    ok=mbedtls_ctr_drbg_seed(&rng,mbedtls_entropy_func,&ent,(const unsigned char*)NAME,sizeof NAME)==0;
  }
  ~random_t() {mbedtls_ctr_drbg_free(&rng); mbedtls_entropy_free(&ent);}
};
bool new_key(mbedtls_pk_context&k,random_t&r) {
  return r.ok&&mbedtls_pk_setup(&k,mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY))==0&&
    mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1,mbedtls_pk_ec(k),mbedtls_ctr_drbg_random,&r.rng)==0;
}
// signs a certificate. dns "": the authority itself
std::string write_cert(mbedtls_pk_context&key,mbedtls_pk_context&by,const std::string&subject,const std::string&issuer,const std::string&dns,int64_t from,int64_t to,random_t&r) {
  mbedtls_x509write_cert w; mbedtls_x509write_crt_init(&w);
  struct end {mbedtls_x509write_cert*w; ~end() {mbedtls_x509write_crt_free(w);}} e{&w};
  unsigned char serial[16];
  if (mbedtls_ctr_drbg_random(&r.rng,serial,sizeof serial)!=0) return "";
  serial[0]=(unsigned char)((serial[0]&0x7f)|0x40);
  const bool ca=dns.empty();
  mbedtls_x509write_crt_set_version(&w,MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&w,MBEDTLS_MD_SHA256);
  mbedtls_x509write_crt_set_subject_key(&w,&key);
  mbedtls_x509write_crt_set_issuer_key(&w,&by);
  mbedtls_x509_san_list san{};
  san.node.type=MBEDTLS_X509_SAN_DNS_NAME;
  san.node.san.unstructured_name.p=(unsigned char*)dns.data(); san.node.san.unstructured_name.len=dns.size();
  // websites only: not for programs, mail or anything else
  mbedtls_asn1_sequence eku{};
  eku.buf.tag=MBEDTLS_ASN1_OID; eku.buf.p=(unsigned char*)MBEDTLS_OID_SERVER_AUTH; eku.buf.len=MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH);
  if (mbedtls_x509write_crt_set_subject_name(&w,subject.c_str())!=0||mbedtls_x509write_crt_set_issuer_name(&w,issuer.c_str())!=0||
      mbedtls_x509write_crt_set_serial_raw(&w,serial,sizeof serial)!=0||
      mbedtls_x509write_crt_set_validity(&w,stamp(from).c_str(),stamp(to).c_str())!=0||
      mbedtls_x509write_crt_set_basic_constraints(&w,ca,ca?0:-1)!=0||
      mbedtls_x509write_crt_set_key_usage(&w,ca?MBEDTLS_X509_KU_KEY_CERT_SIGN:MBEDTLS_X509_KU_DIGITAL_SIGNATURE)!=0||
      mbedtls_x509write_crt_set_ext_key_usage(&w,&eku)!=0||
      mbedtls_x509write_crt_set_subject_key_identifier(&w)!=0||mbedtls_x509write_crt_set_authority_key_identifier(&w)!=0||
      (!ca&&mbedtls_x509write_crt_set_subject_alternative_name(&w,&san)!=0)) return "";
  std::vector<unsigned char> b(8192);
  return mbedtls_x509write_crt_pem(&w,b.data(),b.size(),mbedtls_ctr_drbg_random,&r.rng)==0?std::string((const char*)b.data()):"";
}
// a new file that nobody else can read, not even for a moment, then in the place of the old one
bool write_secret(const std::string&p,const std::string&s) {
  const std::string t=p+".new";
  std::error_code e; fs::remove(t,e);
#ifdef _WIN32
  // this account, the system and administrators
  HANDLE tok=nullptr; std::string who;
  if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&tok)) return false;
  DWORD n=0; GetTokenInformation(tok,TokenUser,nullptr,0,&n);
  std::vector<char> b(n?n:1); LPSTR sid=nullptr;
  if (GetTokenInformation(tok,TokenUser,b.data(),n,&n)&&ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(b.data())->User.Sid,&sid)) {who=sid; LocalFree(sid);}
  CloseHandle(tok);
  SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,FALSE};
  if (who.empty()||!ConvertStringSecurityDescriptorToSecurityDescriptorA(("D:P(A;;FA;;;"+who+")(A;;FA;;;SY)(A;;FA;;;BA)").c_str(),SDDL_REVISION_1,&sa.lpSecurityDescriptor,nullptr)) return false;
  HANDLE f=CreateFileW(fs::path(t).c_str(),GENERIC_WRITE,0,&sa,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  LocalFree(sa.lpSecurityDescriptor);
  if (f==INVALID_HANDLE_VALUE) return false;
  DWORD put=0; bool ok=WriteFile(f,s.data(),(DWORD)s.size(),&put,nullptr)&&put==s.size();
  CloseHandle(f);
#else
  const int f=open(t.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
  if (f<0) return false;
  bool ok=write(f,s.data(),s.size())==(ssize_t)s.size();
  ok=close(f)==0&&ok;
#endif
  if (ok) {fs::rename(t,p,e); ok=!e;}
  if (!ok) fs::remove(t,e);
  return ok;
}
bool name_ok(const std::string&n) {
  if (n.empty()||n.size()>253||n.find('.')==std::string::npos) return false;
  for (char c:n) if (!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='.'||c=='_')) return false;
  return true;
}
// the socket does not block; this waits, so that nobody holds a connection for long
struct line {sock_t s; int64_t until;};
bool ready(const line&l,bool out) {
  const int64_t left=l.until-ticks();
  if (left<=0) return false;
#ifdef _WIN32
  WSAPOLLFD p{}; p.fd=l.s; p.events=out?POLLOUT:POLLIN; return WSAPoll(&p,1,(INT)left)>0;
#else
  pollfd p{}; p.fd=l.s; p.events=out?POLLOUT:POLLIN; return poll(&p,1,(int)left)>0;
#endif
}
int on_send(void*c,const unsigned char*b,size_t n) {
  const line&l=*static_cast<line*>(c);
  if (!ready(l,true)) return MBEDTLS_ERR_SSL_TIMEOUT;
#ifdef MSG_NOSIGNAL
  const int k=(int)send(l.s,(const char*)b,(int)n,MSG_NOSIGNAL);
#else
  const int k=(int)send(l.s,(const char*)b,(int)n,0);
#endif
  return k>0?k:MBEDTLS_ERR_SSL_CONN_EOF;
}
int on_recv(void*c,unsigned char*b,size_t n) {
  const line&l=*static_cast<line*>(c);
  if (!ready(l,false)) return MBEDTLS_ERR_SSL_TIMEOUT;
  const int k=(int)recv(l.s,(char*)b,(int)n,0);
  return k>0?k:k==0?0:MBEDTLS_ERR_SSL_CONN_EOF;
}
}

struct webca::inner {
  random_t rnd; mbedtls_pk_context key,site; mbedtls_x509_crt crt; std::string name; bool site_ok=false;
  inner() {mbedtls_pk_init(&key); mbedtls_pk_init(&site); mbedtls_x509_crt_init(&crt);}
  ~inner() {mbedtls_x509_crt_free(&crt); mbedtls_pk_free(&site); mbedtls_pk_free(&key);}
};
struct webca::leaf {
  mbedtls_x509_crt crt; int64_t at=0;
  leaf() {mbedtls_x509_crt_init(&crt);}
  ~leaf() {mbedtls_x509_crt_free(&crt);}
};
webca::webca():in_(std::make_unique<inner>()) {}
webca::~webca()=default;

bool webca::read(const std::string&all) {
  inner&x=*in_;
  const auto*p=(const unsigned char*)all.c_str(); const size_t n=all.size()+1;
  if (!x.rnd.ok||mbedtls_pk_parse_key(&x.key,p,n,nullptr,0,mbedtls_ctr_drbg_random,&x.rnd.rng)!=0||mbedtls_x509_crt_parse(&x.crt,p,n)!=0) return false;
  if (mbedtls_pk_check_pair(&x.crt.pk,&x.key,mbedtls_ctr_drbg_random,&x.rnd.rng)!=0||!mbedtls_x509_crt_get_ca_istrue(&x.crt)) return false;
  char b[300];
  // its name as text, to sign with: "O=..., CN=..." as it was given
  if (mbedtls_x509_dn_gets(b,sizeof b,&x.crt.subject)<=0) return false;
  x.name=b;
  const size_t at=all.find("-----BEGIN CERTIFICATE");
  if (at==std::string::npos) return false;
  pem_=all.substr(at);
  fp_=fp_sha256(x.crt.raw.p,x.crt.raw.len);
  since_=ms_of(x.crt.valid_from)+DAY*1000; until_=ms_of(x.crt.valid_to);
  return x.site_ok=new_key(x.site,x.rnd);    // the pages' key: only in memory, new at every start
}
std::unique_ptr<webca> webca::load(const std::string&dir) {
  std::ifstream f(dir+"/webca.pem",std::ios::binary);
  if (!f) return nullptr;
  std::stringstream s; s<<f.rdbuf();
  std::unique_ptr<webca> c(new webca);
  return c->read(s.str())?std::move(c):nullptr;
}
std::unique_ptr<webca> webca::make(const std::string&dir,std::string&err) {
  random_t r; mbedtls_pk_context k; mbedtls_pk_init(&k);
  struct end {mbedtls_pk_context*k; ~end() {mbedtls_pk_free(k);}} e{&k};
  unsigned char id[4];
  err="the certificate could not be made";
  if (!new_key(k,r)||mbedtls_ctr_drbg_random(&r.rng,id,sizeof id)!=0) return nullptr;
  char tag[12]; std::snprintf(tag,sizeof tag," %02x%02x%02x%02x",id[0],id[1],id[2],id[3]);     // each one has its own name
  const std::string name=std::string("O=Computer Inspector, CN=")+NAME+tag;
  const int64_t now=(int64_t)std::time(nullptr);
  const std::string crt=write_cert(k,k,name,name,"",now-DAY,now+YEARS*365*DAY,r);
  std::vector<unsigned char> b(4096);
  if (crt.empty()||mbedtls_pk_write_key_pem(&k,b.data(),b.size())!=0) return nullptr;
  std::string all=std::string((const char*)b.data())+crt;
  std::unique_ptr<webca> c(new webca);
  if (!c->read(all)) return nullptr;
  err="webca.pem could not be written";
  if (!write_secret(dir+"/webca.pem",all)) return nullptr;
  err.clear();
  return c;
}
bool webca::drop(const std::string&dir) {std::error_code e; fs::remove(dir+"/webca.pem",e); return !e;}

std::shared_ptr<webca::leaf> webca::leaf_for(const std::string&name) {
  std::lock_guard<std::mutex> lock(mu_);     // also for the random numbers
  const int64_t now=(int64_t)std::time(nullptr);
  auto i=made_.find(name);
  if (i!=made_.end()&&std::llabs(now-i->second->at)<DAY) return i->second;
  if (made_.size()>=500) made_.clear();
  auto l=std::make_shared<leaf>();
  const std::string pem=write_cert(in_->site,in_->key,"O=Computer Inspector, CN=Blocked page",in_->name,name,now-DAY,now+7*DAY,in_->rnd);
  if (pem.empty()||mbedtls_x509_crt_parse(&l->crt,(const unsigned char*)pem.c_str(),pem.size()+1)!=0) return nullptr;
  l->at=now;
  return made_[name]=l;
}
void webca::serve(intptr_t sock,int64_t ms,const std::function<bool(const std::string&)>&may,const std::string&page) {
  if (!in_->site_ok) return;
  struct visit {
    webca*me; const std::function<bool(const std::string&)>*may; std::shared_ptr<leaf> l;
    mbedtls_ssl_context ssl; mbedtls_ssl_config conf; random_t rnd;
    visit() {mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&conf);}
    ~visit() {mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);}
  } v;
  v.me=this; v.may=&may;
  line l{(sock_t)sock,ticks()+ms};
  if (!v.rnd.ok||mbedtls_ssl_config_defaults(&v.conf,MBEDTLS_SSL_IS_SERVER,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)!=0) return;
  mbedtls_ssl_conf_rng(&v.conf,mbedtls_ctr_drbg_random,&v.rnd.rng);
  mbedtls_ssl_conf_sni(&v.conf,[](void*p,mbedtls_ssl_context*ssl,const unsigned char*n,size_t len) {
    visit&w=*static_cast<visit*>(p);
    std::string name((const char*)n,len);
    for (char&c:name) if (c>='A'&&c<='Z') c=(char)(c+32);
    if (!name_ok(name)||!(*w.may)(name)||!(w.l=w.me->leaf_for(name))) return -1;
    return mbedtls_ssl_set_hs_own_cert(ssl,&w.l->crt,&w.me->in_->site);
  },&v);
  if (mbedtls_ssl_setup(&v.ssl,&v.conf)!=0) return;
  mbedtls_ssl_set_bio(&v.ssl,&l,on_send,on_recv,nullptr);
  auto again=[](int r){return r==MBEDTLS_ERR_SSL_WANT_READ||r==MBEDTLS_ERR_SSL_WANT_WRITE;};
  int r;
  do r=mbedtls_ssl_handshake(&v.ssl); while (again(r));
  if (r!=0) return;
  std::string rq;
  while (rq.size()<16384&&rq.find("\r\n\r\n")==std::string::npos) {
    unsigned char b[4096];
    r=mbedtls_ssl_read(&v.ssl,b,sizeof b);
    if (again(r)) continue;
    if (r<=0) return;
    rq.append((const char*)b,(size_t)r);
  }
  for (size_t at=0;at<page.size();) {
    r=mbedtls_ssl_write(&v.ssl,(const unsigned char*)page.data()+at,page.size()-at);
    if (again(r)) continue;
    if (r<=0) return;
    at+=(size_t)r;
  }
  mbedtls_ssl_close_notify(&v.ssl);
}
