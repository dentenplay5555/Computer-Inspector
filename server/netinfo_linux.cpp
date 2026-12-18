#include "netinfo.hpp"
#include <ifaddrs.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
// the address this computer talks to others from: with a cable and wi-fi, the one the system
// prefers. connecting a udp socket only looks up the route, nothing is sent
static std::string routed_ip() {
  int s=socket(AF_INET,SOCK_DGRAM,0);
  if (s<0) return "";
  sockaddr_in to{};
  to.sin_family=AF_INET; to.sin_port=htons(9);
  inet_pton(AF_INET,"192.0.2.1",&to.sin_addr);   // reserved for documentation
  sockaddr_in me{};
  socklen_t n=sizeof me;
  char ip[INET_ADDRSTRLEN]="";
  if (connect(s,(sockaddr*)&to,sizeof to)==0&&getsockname(s,(sockaddr*)&me,&n)==0) inet_ntop(AF_INET,&me.sin_addr,ip,sizeof ip);
  close(s);
  return ip;
}
netif ipvfour() {
  const std::string best=routed_ip();
  struct ifaddrs *inter=nullptr;
  if (getifaddrs(&inter)==-1) return netif{};
  netif rst;
  bool tunnel=false;                         // rst is a vpn, which the other computers cannot reach
  for (auto *ifa=inter; ifa!=nullptr; ifa=ifa->ifa_next) {
    if (!ifa->ifa_addr) continue;
    if (ifa->ifa_addr->sa_family!=AF_INET) continue;
    if (!(ifa->ifa_flags&IFF_UP)) continue;
    if ((ifa->ifa_flags&IFF_LOOPBACK)) continue;
    char ip[INET_ADDRSTRLEN];
    auto *addr=reinterpret_cast<sockaddr_in*>(ifa->ifa_addr);
    if(!inet_ntop(AF_INET,&addr->sin_addr,ip,sizeof(ip)))continue;
    const bool tun=(ifa->ifa_flags&IFF_POINTOPOINT)!=0;
    // the first one, unless the preferred one comes; a vpn only if there is nothing else
    if (!rst.net_ip.empty()&&!(tunnel&&!tun)&&(tun||best!=ip)) continue;
    tunnel=tun;
    rst.net_inter=ifa->ifa_name;
    rst.net_ip=ip;
    if (!tun&&(best.empty()||best==ip)) break;
  }
  freeifaddrs(inter);
  return rst;
}
