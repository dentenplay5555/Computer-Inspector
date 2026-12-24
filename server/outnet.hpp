#pragma once
// connections that this server makes to others: to see whether a service answers, and to send notifications.
// certificates are checked against the ones this system trusts. nothing here is ever tried twice by itself.
// why: "" or one of: no such name, refused, no route, timeout, closed, tls, bad answer, certificate <what>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace outnet {
struct trust {bool any=false; std::string fp;};        // any: do not look. fp: this very certificate too (sha-256, hex, at least its first 32 digits)
class line {                                           // one connection, with one time limit for everything on it
public:
  line(int wait_ms); ~line();
  bool open(const std::string&host,int port);
  bool tls(const std::string&host,const trust&t={});
  bool put(const std::string&s);
  bool get(std::string&more);                          // adds what came. false: over; why() says when that was not in order
  bool secure() const;
  const std::string&why() const;
  std::string fp() const;                              // of the other side's certificate
private:
  struct in; std::unique_ptr<in> p_;
};
struct ans {int st=0,ms=0; std::string body,why,head;};
using heads=std::vector<std::pair<std::string,std::string>>;
bool split(const std::string&url,bool&tls,std::string&host,int&port,std::string&path);     // http:// and https:// only
ans http(const std::string&how,const std::string&url,const heads&h,const std::string&body,int wait_ms,const trust&t={},size_t most=256*1024);
ans tcp(const std::string&host,int port,int wait_ms);
ans ping(const std::string&host,int wait_ms);
// server "": as this system does it. body: the addresses, with spaces between
ans dns(const std::string&name,const std::string&server,int wait_ms);
bool host_ok(const std::string&s);                     // a name or an address
}
