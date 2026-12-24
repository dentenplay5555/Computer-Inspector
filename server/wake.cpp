#include "wake.hpp"
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

bool mac_ok(const std::string&s) {
  if (s.size()!=17||s=="00:00:00:00:00:00"||s=="ff:ff:ff:ff:ff:ff") return false;
  for (size_t i=0;i<17;i++) if (i%3==2?s[i]!=':':!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f'))) return false;
  return true;
}
namespace {
struct net {uint32_t me,all;};               // own address and everyone's there, as on the wire
std::vector<net> nets() {
  std::vector<net> v;
#ifdef _WIN32
  ULONG len=0; const ULONG fl=GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER;
  GetAdaptersAddresses(AF_INET,fl,nullptr,nullptr,&len);
  std::vector<unsigned char> b(len+4096); len=(ULONG)b.size();
  auto*a=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(b.data());
  if (GetAdaptersAddresses(AF_INET,fl,nullptr,a,&len)!=NO_ERROR) return v;
  for (;a;a=a->Next) {
    if (a->OperStatus!=IfOperStatusUp||a->IfType==IF_TYPE_SOFTWARE_LOOPBACK||a->IfType==IF_TYPE_PPP||a->IfType==IF_TYPE_TUNNEL) continue;
    for (auto*u=a->FirstUnicastAddress;u;u=u->Next) {
      const uint32_t me=reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr;
      const int p=u->OnLinkPrefixLength;
      if (p>0&&p<31) v.push_back({me,me|htonl(0xffffffffu>>p)});
    }
  }
#else
  ifaddrs*all=nullptr;
  if (getifaddrs(&all)!=0) return v;
  for (auto*i=all;i;i=i->ifa_next)
    if (i->ifa_addr&&i->ifa_addr->sa_family==AF_INET&&(i->ifa_flags&IFF_UP)&&(i->ifa_flags&IFF_BROADCAST)&&i->ifa_broadaddr)
      v.push_back({reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr,reinterpret_cast<sockaddr_in*>(i->ifa_broadaddr)->sin_addr.s_addr});
  freeifaddrs(all);
#endif
  return v;
}
}
int wake_send(const std::vector<std::string>&macs) {
  std::vector<std::string> ps;
  for (auto&m:macs) if (mac_ok(m)) {
    std::string one,p(6,'\xff');
    for (size_t i=0;i<17;i+=3) one+=(char)std::strtol(m.substr(i,2).c_str(),nullptr,16);
    for (int i=0;i<16;i++) p+=one;
    ps.push_back(p);
  }
  if (ps.empty()) return 0;
  std::vector<decltype(socket(0,0,0))> ss;
  std::vector<net> ns;
  for (auto&n:nets()) {
    const auto s=socket(AF_INET,SOCK_DGRAM,0);
    const int on=1; sockaddr_in me{}; me.sin_family=AF_INET; me.sin_addr.s_addr=n.me;
    setsockopt(s,SOL_SOCKET,SO_BROADCAST,reinterpret_cast<const char*>(&on),sizeof on);
    bind(s,(sockaddr*)&me,sizeof me);        // so that it leaves through this card
    ss.push_back(s); ns.push_back(n);
  }
  std::vector<bool> ok(ss.size());
  for (int round=0;round<3;round++) {        // udp: one may get lost
    if (round) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    for (size_t i=0;i<ss.size();i++) for (uint32_t to:{ns[i].all,(uint32_t)0xffffffffu}) {
      sockaddr_in a{}; a.sin_family=AF_INET; a.sin_port=htons(9); a.sin_addr.s_addr=to;
      for (auto&p:ps) if (sendto(ss[i],p.data(),(int)p.size(),0,(sockaddr*)&a,sizeof a)==(int)p.size()) ok[i]=true;
    }
  }
  int n=0;
  for (size_t i=0;i<ss.size();i++) {
    n+=ok[i];
#ifdef _WIN32
    closesocket(ss[i]);
#else
    close(ss[i]);
#endif
  }
  return n;
}
