#include "pin.hpp"
#include "common/tlspin.hpp"
#include <cstdlib>
#include <cstring>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pem.h>
#include <mbedtls/ssl.h>

namespace {
struct tls {
  mbedtls_net_context net;
  mbedtls_ssl_context ssl;
  mbedtls_ssl_config conf;
  mbedtls_entropy_context ent;
  mbedtls_ctr_drbg_context rng;
  tls() {mbedtls_net_init(&net); mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&conf); mbedtls_entropy_init(&ent); mbedtls_ctr_drbg_init(&rng);}
  ~tls() {mbedtls_net_free(&net); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf); mbedtls_ctr_drbg_free(&rng); mbedtls_entropy_free(&ent);}
};
std::string why(int rc) {char b[160]; mbedtls_strerror(rc,b,sizeof b); return b;}
}  // namespace

// connected, and the certificate is the one of the pin
static pin_result dial(tls& t,const std::string& host,int port,const std::string& pin,std::string& info) {
  const char* pers="computer-inspector-pin";
  if (mbedtls_ctr_drbg_seed(&t.rng,mbedtls_entropy_func,&t.ent,(const unsigned char*)pers,std::strlen(pers))!=0) {info="random number setup failed"; return pin_result::unreachable;}
  std::string p=std::to_string(port);
  if (int rc=mbedtls_net_connect(&t.net,host.c_str(),p.c_str(),MBEDTLS_NET_PROTO_TCP)) {info="cannot reach "+host+":"+p+" ("+why(rc)+")"; return pin_result::unreachable;}
  mbedtls_ssl_config_defaults(&t.conf,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT);
  // no CA check here on purpose: the fingerprint comparison below is stricter
  mbedtls_ssl_conf_authmode(&t.conf,MBEDTLS_SSL_VERIFY_NONE);
  mbedtls_ssl_conf_rng(&t.conf,mbedtls_ctr_drbg_random,&t.rng);
  mbedtls_ssl_conf_read_timeout(&t.conf,5000);
  if (mbedtls_ssl_setup(&t.ssl,&t.conf)!=0) {info="TLS setup failed"; return pin_result::unreachable;}
  mbedtls_ssl_set_bio(&t.ssl,&t.net,mbedtls_net_send,mbedtls_net_recv,mbedtls_net_recv_timeout);
  int rc;
  while ((rc=mbedtls_ssl_handshake(&t.ssl))==MBEDTLS_ERR_SSL_WANT_READ||rc==MBEDTLS_ERR_SSL_WANT_WRITE) {}
  if (rc!=0) {info="TLS handshake with "+host+":"+p+" failed ("+why(rc)+")"; return pin_result::unreachable;}
  const mbedtls_x509_crt* c=mbedtls_ssl_get_peer_cert(&t.ssl);
  if (!c) {info="the server sent no certificate"; return pin_result::unreachable;}
  std::string fp=fp_sha256(c->raw.p,c->raw.len);
  if (!fp_matches(pin,fp)) {
    info="the server's certificate "+fp_pin(fp)+" does not match --pin "+pin+
         " (wrong pin, a reinstalled server, or someone pretending to be the server)";
    mbedtls_ssl_close_notify(&t.ssl);
    return pin_result::mismatch;
  }
  return pin_result::ok;
}

pin_result fetch_pinned_cert(const std::string& host,int port,const std::string& pin,std::string& pem,std::string& info) {
  tls t;
  const pin_result r=dial(t,host,port,pin,info);
  if (r!=pin_result::ok) return r;
  const mbedtls_x509_crt* c=mbedtls_ssl_get_peer_cert(&t.ssl);
  unsigned char buf[8192];
  size_t olen=0;
  if (mbedtls_pem_write_buffer("-----BEGIN CERTIFICATE-----\n","-----END CERTIFICATE-----\n",
                               c->raw.p,c->raw.len,buf,sizeof buf,&olen)!=0) {info="cannot encode the certificate"; return pin_result::unreachable;}
  pem.assign((const char*)buf);
  mbedtls_ssl_close_notify(&t.ssl);
  return pin_result::ok;
}

pin_result pinned_get(const std::string& host,int port,const std::string& pin,const std::string& path,std::string& body,std::string& info) {
  tls t;
  const pin_result r=dial(t,host,port,pin,info);
  if (r!=pin_result::ok) return r;
  const std::string rq="GET "+path+" HTTP/1.1\r\nHost: "+host+"\r\nConnection: close\r\n\r\n";
  info="no answer to "+path;
  for (size_t at=0;at<rq.size();) {
    const int n=mbedtls_ssl_write(&t.ssl,(const unsigned char*)rq.data()+at,rq.size()-at);
    if (n==MBEDTLS_ERR_SSL_WANT_READ||n==MBEDTLS_ERR_SSL_WANT_WRITE) continue;
    if (n<=0) return pin_result::unreachable;
    at+=(size_t)n;
  }
  std::string in;
  size_t head=std::string::npos,len=0;
  while (in.size()<(1u<<20)) {
    unsigned char b[4096];
    const int n=mbedtls_ssl_read(&t.ssl,b,sizeof b);
    if (n==MBEDTLS_ERR_SSL_WANT_READ||n==MBEDTLS_ERR_SSL_WANT_WRITE) continue;
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
    if (n==MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
#endif
    if (n<=0) return pin_result::unreachable;                    // cut off: half a list is no list
    in.append((const char*)b,(size_t)n);
    if (head==std::string::npos) {
      head=in.find("\r\n\r\n");
      if (head==std::string::npos) continue;
      std::string h=in.substr(0,head);
      for (char& c:h) if (c>='A'&&c<='Z') c=(char)(c+32);
      const size_t l=h.find("\r\ncontent-length:");
      if (h.compare(0,5,"http/")!=0||h.find(" 200")!=8||l==std::string::npos) {info="the server does not know "+path+" (older server?)"; return pin_result::unreachable;}
      len=(size_t)std::strtoul(h.c_str()+l+17,nullptr,10);
    }
    if (in.size()>=head+4+len) {
      body=in.substr(head+4,len);
      mbedtls_ssl_close_notify(&t.ssl);
      info.clear();
      return pin_result::ok;
    }
  }
  return pin_result::unreachable;
}

bool pin_from_cert_file(const std::string& path,std::string& pin,std::string& err) {
  mbedtls_x509_crt c;
  mbedtls_x509_crt_init(&c);
  bool ok=mbedtls_x509_crt_parse_file(&c,path.c_str())==0;
  if (ok) pin=fp_pin(fp_sha256(c.raw.p,c.raw.len));
  else err="cannot read the certificate "+path;
  mbedtls_x509_crt_free(&c);
  return ok;
}
