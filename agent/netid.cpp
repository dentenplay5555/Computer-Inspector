#include "netid.hpp"
#include <cstdio>
#include <cstring>
#include <vector>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __APPLE__
#include <net/if_dl.h>
#else
#include <netpacket/packet.h>
#endif
#endif

static std::string hex(const unsigned char*b,size_t n) {
  if (n!=6) return "";
  bool any=false; for (size_t i=0;i<6;i++) any=any||b[i];
  char s[18]; std::snprintf(s,sizeof s,"%02x:%02x:%02x:%02x:%02x:%02x",b[0],b[1],b[2],b[3],b[4],b[5]);
  return any?s:"";
}
std::string net_mac(const std::string&host) {
  // the address this pc talks to the server from. connecting a udp socket sends nothing
  addrinfo want{},*to=nullptr; want.ai_family=AF_INET; want.ai_socktype=SOCK_DGRAM;
  if (getaddrinfo(host.c_str(),"9",&want,&to)!=0||!to) return "";
  sockaddr_in me{}; socklen_t n=sizeof me;
  const auto s=socket(AF_INET,SOCK_DGRAM,0);
  bool ok=connect(s,to->ai_addr,(socklen_t)to->ai_addrlen)==0&&getsockname(s,(sockaddr*)&me,&n)==0;
  freeaddrinfo(to);
#ifdef _WIN32
  closesocket(s);
  if (!ok) return "";
  ULONG len=0; std::string r;
  const ULONG fl=GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER;
  GetAdaptersAddresses(AF_INET,fl,nullptr,nullptr,&len);
  std::vector<unsigned char> b(len+4096); len=(ULONG)b.size();
  auto*a=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(b.data());
  if (GetAdaptersAddresses(AF_INET,fl,nullptr,a,&len)!=NO_ERROR) return "";
  for (;a;a=a->Next) for (auto*u=a->FirstUnicastAddress;u;u=u->Next)
    if (reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr==me.sin_addr.s_addr) r=hex(a->PhysicalAddress,a->PhysicalAddressLength);
  return r;
#else
  close(s);
  ifaddrs*all=nullptr; std::string name,r;
  if (!ok||getifaddrs(&all)!=0) return "";
  for (auto*i=all;i;i=i->ifa_next)
    if (i->ifa_addr&&i->ifa_addr->sa_family==AF_INET&&!(i->ifa_flags&IFF_LOOPBACK)&&reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr==me.sin_addr.s_addr) name=i->ifa_name;
  for (auto*i=all;i&&!name.empty();i=i->ifa_next) {
    if (!i->ifa_addr||name!=i->ifa_name) continue;
#ifdef __APPLE__
    if (i->ifa_addr->sa_family==AF_LINK) {auto*l=reinterpret_cast<sockaddr_dl*>(i->ifa_addr); r=hex(reinterpret_cast<unsigned char*>(LLADDR(l)),l->sdl_alen);}
#else
    if (i->ifa_addr->sa_family==AF_PACKET) {auto*l=reinterpret_cast<sockaddr_ll*>(i->ifa_addr); r=hex(l->sll_addr,l->sll_halen);}
#endif
  }
  freeifaddrs(all);
  return r;
#endif
}
