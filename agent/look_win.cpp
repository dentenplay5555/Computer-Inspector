#include "look.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <tcpmib.h>
#include <netioapi.h>
#include <wlanapi.h>
#include <objbase.h>
#include <tcpestats.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <winioctl.h>
#include <batclass.h>
#include <setupapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
using json=nlohmann::json;
namespace {
std::string utf8(const wchar_t*w,int n=-1) {
  if (!w||!n) return "";
  const int k=WideCharToMultiByte(CP_UTF8,0,w,n,nullptr,0,nullptr,nullptr);
  std::string s(k>0?k:0,'\0');
  if (k>0) WideCharToMultiByte(CP_UTF8,0,w,n,&s[0],k,nullptr,nullptr);
  while (!s.empty()&&!s.back()) s.pop_back();
  return s;
}
uint64_t num(const FILETIME&f) {return (uint64_t)f.dwHighDateTime<<32|f.dwLowDateTime;}
int64_t unix_ms(uint64_t f) {return f?(int64_t)(f/10000)-11644473600000ll:0;}
struct seen {std::string name,path; uint64_t start=0,cpu=0,ram=0,rx=0,tx=0; int conns=0; bool bytes=false;};
// bytes of each connection; the system counts them only for administrators, and once it was told to
template<class ROW,class SET,class GET> void bytes_of(ROW row,seen&s,bool begin,SET set,GET get) {
  if (begin) {TCP_ESTATS_DATA_RW_v0 rw{}; rw.EnableCollection=TRUE; set(&row,TcpConnectionEstatsData,(PUCHAR)&rw,0,sizeof rw,0);}
  TCP_ESTATS_DATA_ROD_v0 d{};
  if (get(&row,TcpConnectionEstatsData,nullptr,0,0,nullptr,0,0,(PUCHAR)&d,0,sizeof d)==NO_ERROR) {s.rx+=d.DataBytesIn; s.tx+=d.DataBytesOut; s.bytes=true;}
}
std::map<DWORD,seen> all(bool begin) {
  std::map<DWORD,seen> m;
  HANDLE sn=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
  if (sn==INVALID_HANDLE_VALUE) return m;
  PROCESSENTRY32W e{}; e.dwSize=sizeof e;
  for (BOOL ok=Process32FirstW(sn,&e);ok;ok=Process32NextW(sn,&e)) {
    if (e.th32ProcessID<=4) continue;        // idle, system
    seen&s=m[e.th32ProcessID]; s.name=utf8(e.szExeFile);
    HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,e.th32ProcessID);
    if (!h) continue;                        // another user's: its name only
    FILETIME c,x,k,u;
    if (GetProcessTimes(h,&c,&x,&k,&u)) {s.start=num(c); s.cpu=num(k)+num(u);}
    PROCESS_MEMORY_COUNTERS_EX p{}; p.cb=sizeof p;
    if (K32GetProcessMemoryInfo(h,(PROCESS_MEMORY_COUNTERS*)&p,sizeof p)) s.ram=p.WorkingSetSize;
    wchar_t w[1024]; DWORD n=1024;
    if (QueryFullProcessImageNameW(h,0,w,&n)) s.path=utf8(w,(int)n);
    CloseHandle(h);
  }
  CloseHandle(sn);
  for (ULONG af:{(ULONG)AF_INET,(ULONG)AF_INET6}) {
    DWORD size=0;
    GetExtendedTcpTable(nullptr,&size,FALSE,af,TCP_TABLE_OWNER_PID_CONNECTIONS,0);
    std::vector<char> b(size+4096); size=(DWORD)b.size();
    if (GetExtendedTcpTable(b.data(),&size,FALSE,af,TCP_TABLE_OWNER_PID_CONNECTIONS,0)!=NO_ERROR) continue;
    if (af==AF_INET) {
      auto*t=(MIB_TCPTABLE_OWNER_PID*)b.data();
      for (DWORD i=0;i<t->dwNumEntries;i++) {
        auto&r=t->table[i]; auto s=m.find(r.dwOwningPid);
        if (r.dwState!=MIB_TCP_STATE_ESTAB||s==m.end()) continue;
        s->second.conns++;
        MIB_TCPROW q{}; q.dwState=r.dwState; q.dwLocalAddr=r.dwLocalAddr; q.dwLocalPort=r.dwLocalPort; q.dwRemoteAddr=r.dwRemoteAddr; q.dwRemotePort=r.dwRemotePort;
        bytes_of(q,s->second,begin,SetPerTcpConnectionEStats,GetPerTcpConnectionEStats);
      }
    } else {
      auto*t=(MIB_TCP6TABLE_OWNER_PID*)b.data();
      for (DWORD i=0;i<t->dwNumEntries;i++) {
        auto&r=t->table[i]; auto s=m.find(r.dwOwningPid);
        if (r.dwState!=MIB_TCP_STATE_ESTAB||s==m.end()) continue;
        s->second.conns++;
        MIB_TCP6ROW q{}; q.State=(MIB_TCP_STATE)r.dwState; memcpy(&q.LocalAddr,r.ucLocalAddr,16); q.dwLocalScopeId=r.dwLocalScopeId; q.dwLocalPort=r.dwLocalPort;
        memcpy(&q.RemoteAddr,r.ucRemoteAddr,16); q.dwRemoteScopeId=r.dwRemoteScopeId; q.dwRemotePort=r.dwRemotePort;
        bytes_of(q,s->second,begin,SetPerTcp6ConnectionEStats,GetPerTcp6ConnectionEStats);
      }
    }
  }
  return m;
}
BOOL CALLBACK window(HWND w,LPARAM a) {
  auto&m=*(std::map<DWORD,bool>*)a;
  if (!IsWindowVisible(w)||GetWindow(w,GW_OWNER)) return TRUE;
  DWORD pid=0; GetWindowThreadProcessId(w,&pid);
  m[pid]=m[pid]||IsHungAppWindow(w);
  return TRUE;
}
std::string reg(HKEY root,const wchar_t*key,const wchar_t*name,REGSAM bits=0) {
  HKEY k; wchar_t w[1024]; DWORD n=sizeof w-2,t=0; std::string s;
  if (RegOpenKeyExW(root,key,0,KEY_READ|bits,&k)!=ERROR_SUCCESS) return s;
  memset(w,0,sizeof w);
  if (RegQueryValueExW(k,name,nullptr,&t,(BYTE*)w,&n)==ERROR_SUCCESS&&(t==REG_SZ||t==REG_EXPAND_SZ)) s=utf8(w);
  RegCloseKey(k);
  const size_t a=s.find_first_not_of(' '),b=s.find_last_not_of(' ');
  return a==std::string::npos?"":s.substr(a,b-a+1);
}
void programs(HKEY root,REGSAM bits,std::set<std::string>&have,json&out) {
  const std::wstring at=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
  HKEY k;
  if (RegOpenKeyExW(root,at.c_str(),0,KEY_READ|bits,&k)!=ERROR_SUCCESS) return;
  wchar_t n[256];
  for (DWORD i=0,c=256;out.size()<1500&&RegEnumKeyExW(k,i,n,&c,nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS;i++,c=256) {
    const std::wstring p=at+L"\\"+n;
    const std::string name=reg(root,p.c_str(),L"DisplayName",bits);
    DWORD sys=0,z=sizeof sys;
    RegGetValueW(root,p.c_str(),L"SystemComponent",RRF_RT_REG_DWORD|(bits==KEY_WOW64_32KEY?RRF_SUBKEY_WOW6432KEY:RRF_SUBKEY_WOW6464KEY),nullptr,&sys,&z);
    if (name.empty()||sys==1||!reg(root,p.c_str(),L"ParentKeyName",bits).empty()) continue;      // parts and updates
    const std::string ver=reg(root,p.c_str(),L"DisplayVersion",bits);
    if (have.insert(name+"|"+ver).second) out.push_back({{"name",name.substr(0,200)},{"ver",ver.substr(0,60)},{"by",reg(root,p.c_str(),L"Publisher",bits).substr(0,100)}});
  }
  RegCloseKey(k);
}
std::vector<double> ping(const std::string&host,int n) {
  std::vector<double> ms;
  addrinfo h{},*r=nullptr; h.ai_family=AF_INET;
  if (host.empty()||getaddrinfo(host.c_str(),nullptr,&h,&r)!=0||!r) return ms;
  const IPAddr to=((sockaddr_in*)r->ai_addr)->sin_addr.s_addr;
  freeaddrinfo(r);
  HANDLE i=IcmpCreateFile();
  if (i==INVALID_HANDLE_VALUE) return ms;
  LARGE_INTEGER f,a,b; QueryPerformanceFrequency(&f);
  for (int k=0;k<n;k++) {
    char data[32]={0},out[sizeof(ICMP_ECHO_REPLY)+64];
    QueryPerformanceCounter(&a);
    const DWORD got=IcmpSendEcho(i,to,data,sizeof data,nullptr,out,sizeof out,800);
    QueryPerformanceCounter(&b);             // the reply itself has whole milliseconds only
    if (got&&((ICMP_ECHO_REPLY*)out)->Status==IP_SUCCESS) ms.push_back((b.QuadPart-a.QuadPart)*1000.0/f.QuadPart);
    Sleep(100);
  }
  IcmpCloseHandle(i);
  return ms;
}
std::vector<char> adapters(bool dns=false) {
  std::vector<char> b(64*1024); ULONG n=(ULONG)b.size();
  const ULONG f=GAA_FLAG_INCLUDE_GATEWAYS|GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|(dns?0:GAA_FLAG_SKIP_DNS_SERVER);
  ULONG e=GetAdaptersAddresses(AF_INET,f,nullptr,(IP_ADAPTER_ADDRESSES*)b.data(),&n);
  if (e==ERROR_BUFFER_OVERFLOW) {b.resize(n); e=GetAdaptersAddresses(AF_INET,f,nullptr,(IP_ADAPTER_ADDRESSES*)b.data(),&n);}
  if (e!=NO_ERROR) b.clear();
  return b;
}
std::string ip4(const SOCKET_ADDRESS&a) {
  char s[64]="";
  if (a.lpSockaddr&&a.lpSockaddr->sa_family==AF_INET) inet_ntop(AF_INET,&((sockaddr_in*)a.lpSockaddr)->sin_addr,s,sizeof s);
  return s;
}
}
json look_procs() {
  const auto a=all(true); const ULONGLONG t0=GetTickCount64();
  Sleep(2000);
  const auto b=all(false); const double s=std::max<double>(.5,(GetTickCount64()-t0)/1000.0);
  std::map<DWORD,bool> hung; EnumWindows(window,(LPARAM)&hung);
  SYSTEM_INFO si; GetSystemInfo(&si);
  const DWORD me=GetCurrentProcessId();
  json out=json::array();
  for (auto&[pid,p]:b) {
    const auto w=a.find(pid); const bool same=w!=a.end()&&w->second.start==p.start;
    json j={{"pid",pid},{"name",p.name},{"path",p.path},{"start",unix_ms(p.start)},{"ram",std::round(p.ram/1048576.0*10)/10},{"conns",p.conns}};
    if (p.start) j["cpu"]=same&&p.cpu>=w->second.cpu?std::round((p.cpu-w->second.cpu)/1e7/s/si.dwNumberOfProcessors*1000)/10:0.0;
    if (p.bytes&&same&&w->second.bytes) {
      // a connection that ended in between takes its bytes with it
      j["rx"]=std::round((p.rx>w->second.rx?p.rx-w->second.rx:0)/1024.0/s*10)/10;
      j["tx"]=std::round((p.tx>w->second.tx?p.tx-w->second.tx:0)/1024.0/s*10)/10;
    }
    if (const auto h=hung.find(pid);h!=hung.end()) j["hung"]=h->second;
    if (pid==me) j["own"]=true;
    out.push_back(j);
  }
  return out;
}
json look_net(const std::string&server) {
  json j={{"ifs",json::array()},{"pings",json::array()}};
  std::string gate; ULONG best=~0ul;
  const auto b=adapters();
  if (!b.empty()) for (auto*a=(const IP_ADAPTER_ADDRESSES*)b.data();a;a=a->Next) {
    if (a->IfType==IF_TYPE_SOFTWARE_LOOPBACK) continue;
    const std::string ip=a->FirstUnicastAddress?ip4(a->FirstUnicastAddress->Address):"";
    const bool up=a->OperStatus==IfOperStatusUp;
    if (up&&a->FirstGatewayAddress&&a->Ipv4Metric<best) {const std::string g=ip4(a->FirstGatewayAddress->Address); if (!g.empty()) {gate=g; best=a->Ipv4Metric;}}
    json i={{"name",utf8(a->FriendlyName)},{"up",up},{"kind",a->IfType==IF_TYPE_IEEE80211?"wifi":a->IfType==IF_TYPE_ETHERNET_CSMACD?"cable":"other"},{"ip",ip}};
    if (up&&a->TransmitLinkSpeed!=~0ull) i["mbps"]=a->TransmitLinkSpeed/1000000;
    if (j["ifs"].size()<20) j["ifs"].push_back(i);
  }
  j["gateway"]=gate;
  std::vector<double> g,s,w;
  std::thread t1([&]{g=ping(gate,10);}),t2([&]{s=ping(server,10);}),t3([&]{w=ping("1.1.1.1",10);});
  LARGE_INTEGER f,x,y; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&x);
  addrinfo h{},*r=nullptr; h.ai_family=AF_INET;
  const bool ok=getaddrinfo("example.com",nullptr,&h,&r)==0&&r;
  if (r) freeaddrinfo(r);
  QueryPerformanceCounter(&y);
  t1.join(); t2.join(); t3.join();
  j["pings"]={ping_say("gateway",gate,gate.empty()?0:10,g),ping_say("server",server,10,s),ping_say("internet","1.1.1.1",10,w)};
  j["dns"]={{"ok",ok},{"name","example.com"},{"ms",std::round((y.QuadPart-x.QuadPart)*10000.0/f.QuadPart)/10}};
  return j;
}
static std::string mac_say(const unsigned char*b) {char s[20]; snprintf(s,sizeof s,"%02x:%02x:%02x:%02x:%02x:%02x",b[0],b[1],b[2],b[3],b[4],b[5]); return s;}
// the wi-fi point. loaded here: windows server does not always have it, and newer ones may ask for the location to be on
static void wifi_point(const std::string&guid,json&j) {
  HMODULE d=LoadLibraryExW(L"wlanapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32); if (!d) return;
  const auto open=(decltype(&WlanOpenHandle))GetProcAddress(d,"WlanOpenHandle"); const auto end=(decltype(&WlanCloseHandle))GetProcAddress(d,"WlanCloseHandle");
  const auto ask=(decltype(&WlanQueryInterface))GetProcAddress(d,"WlanQueryInterface"); const auto done=(decltype(&WlanFreeMemory))GetProcAddress(d,"WlanFreeMemory");
  HANDLE h=nullptr; DWORD v=0,n=0; void*p=nullptr; GUID g; const std::wstring w(guid.begin(),guid.end());
  if (open&&end&&ask&&done&&SUCCEEDED(CLSIDFromString(w.c_str(),&g))&&open(2,nullptr,&v,&h)==0) {
    if (ask(h,&g,wlan_intf_opcode_current_connection,nullptr,&n,&p,nullptr)==0&&p) {
      const auto&a=((WLAN_CONNECTION_ATTRIBUTES*)p)->wlanAssociationAttributes; j["ap"]=mac_say(a.dot11Bssid); j["ssid"]=std::string((const char*)a.dot11Ssid.ucSSID,std::min<ULONG>(a.dot11Ssid.uSSIDLength,32)); done(p);
    }
    end(h,nullptr);
  }
  FreeLibrary(d);
}
json look_topo() {
  json j={{"topo",true},{"seen",json::array()},{"dns",json::array()}}; const auto b=adapters(true); const IP_ADAPTER_ADDRESSES*to=nullptr; ULONG best=~0ul; std::string g;
  if (!b.empty()) for (auto*a=(const IP_ADAPTER_ADDRESSES*)b.data();a;a=a->Next)
    if (a->OperStatus==IfOperStatusUp&&a->FirstGatewayAddress&&a->FirstUnicastAddress&&a->Ipv4Metric<best) if (const std::string x=ip4(a->FirstGatewayAddress->Address);!x.empty()) {to=a; g=x; best=a->Ipv4Metric;}
  j["gw"]=g; if (!to) return j;
  j["ip"]=ip4(to->FirstUnicastAddress->Address); j["len"]=to->FirstUnicastAddress->OnLinkPrefixLength; j["kind"]=to->IfType==IF_TYPE_IEEE80211?"wifi":to->IfType==IF_TYPE_ETHERNET_CSMACD?"cable":"other";
  if (to->PhysicalAddressLength==6) j["mac"]=mac_say(to->PhysicalAddress);
  if (j["kind"]=="cable"&&to->TransmitLinkSpeed!=~0ull) j["mbps"]=to->TransmitLinkSpeed/1000000;
  if (j["kind"]=="wifi") wifi_point(to->AdapterName,j);
  for (auto*d=to->FirstDnsServerAddress;d&&j["dns"].size()<4;d=d->Next) if (const std::string x=ip4(d->Address);!x.empty()) j["dns"].push_back(x);
  j["gwok"]=!ping(g,3).empty();                              // also makes the system look its address up
  MIB_IPNET_TABLE2*t=nullptr;
  if (GetIpNetTable2(AF_INET,&t)==NO_ERROR&&t) {
    for (ULONG i=0;i<t->NumEntries&&j["seen"].size()<300;i++) {
      const auto&r=t->Table[i]; if (r.InterfaceIndex!=to->IfIndex||r.PhysicalAddressLength!=6||r.State==NlnsUnreachable||r.State==NlnsIncomplete||r.PhysicalAddress[0]&1) continue;
      char s[64]=""; inet_ntop(AF_INET,&r.Address.Ipv4.sin_addr,s,sizeof s); const std::string m=mac_say(r.PhysicalAddress); if (g==s) j["gwmac"]=m; j["seen"].push_back({s,m});
    }
    FreeMibTable(t);
  }
  return j;
}
json look_inv() {
  const wchar_t*const BIOS=L"HARDWARE\\DESCRIPTION\\System\\BIOS",*const NT=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
  json hw={{"maker",reg(HKEY_LOCAL_MACHINE,BIOS,L"SystemManufacturer")},{"model",reg(HKEY_LOCAL_MACHINE,BIOS,L"SystemProductName")},
    {"board",reg(HKEY_LOCAL_MACHINE,BIOS,L"BaseBoardProduct")},{"bios",reg(HKEY_LOCAL_MACHINE,BIOS,L"BIOSVersion")},
    {"cpu",reg(HKEY_LOCAL_MACHINE,L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",L"ProcessorNameString")}};
  // the serial number is only in the firmware's own table: type 1, the string that byte 7 names
  std::vector<unsigned char> t(GetSystemFirmwareTable('RSMB',0,nullptr,0));
  if (t.size()>8&&GetSystemFirmwareTable('RSMB',0,t.data(),(DWORD)t.size())==t.size())
    for (size_t p=8;p+4<t.size();) {
      const size_t len=t[p+1]; size_t q=p+len; int n=0;
      if (len<4) break;
      while (q<t.size()) {
        const size_t z=std::find(t.begin()+q,t.end(),0)-t.begin();
        if (z==q) break;
        if (++n==(t[p]==1&&len>7?t[p+7]:-1)) hw["serial"]=std::string((char*)&t[q],z-q);
        q=z+1;
      }
      if (t[p]==1||t[p]==127) break;
      p=q+(n?1:2);
    }
  SYSTEM_INFO si; GetSystemInfo(&si); hw["cores"]=si.dwNumberOfProcessors;
  ULONGLONG kb=0; if (GetPhysicallyInstalledSystemMemory(&kb)) hw["ram"]=kb/1024;
  const std::string build=reg(HKEY_LOCAL_MACHINE,NT,L"CurrentBuildNumber"); std::string os=reg(HKEY_LOCAL_MACHINE,NT,L"ProductName");
  if (std::atoi(build.c_str())>=22000&&os.find("Windows 10")==0) os.replace(0,10,"Windows 11");        // the name was never changed there
  hw["os"]=os+" "+reg(HKEY_LOCAL_MACHINE,NT,L"DisplayVersion")+" ("+build+")";
  std::string gpu; DISPLAY_DEVICEW d{}; d.cb=sizeof d; std::set<std::string> had;
  for (DWORD i=0;EnumDisplayDevicesW(nullptr,i,&d,0);i++) if (!(d.StateFlags&DISPLAY_DEVICE_MIRRORING_DRIVER)) {const std::string n=utf8(d.DeviceString); if (!n.empty()&&had.insert(n).second) gpu+=(gpu.empty()?"":", ")+n;}
  hw["gpu"]=gpu; hw["disks"]=json::array(); hw["macs"]=json::array();
  for (int i=0;i<16;i++) {
    HANDLE h=CreateFileW((L"\\\\.\\PhysicalDrive"+std::to_wstring(i)).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    if (h==INVALID_HANDLE_VALUE) continue;
    STORAGE_PROPERTY_QUERY q{}; q.PropertyId=StorageDeviceProperty; char o[1024]={0}; DWORD n=0; std::string name;
    if (DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof q,o,sizeof o-1,&n,nullptr)) {const auto*v=(STORAGE_DEVICE_DESCRIPTOR*)o; if (v->ProductIdOffset&&v->ProductIdOffset<sizeof o) name=o+v->ProductIdOffset;}
    DISK_GEOMETRY_EX g{}; uint64_t size=0;
    if (DeviceIoControl(h,IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,nullptr,0,&g,sizeof g,&n,nullptr)) size=g.DiskSize.QuadPart;
    CloseHandle(h);
    while (!name.empty()&&name.back()==' ') name.pop_back();
    hw["disks"].push_back({{"name",name},{"size",size}});
  }
  const auto b=adapters();
  if (!b.empty()) for (auto*a=(const IP_ADAPTER_ADDRESSES*)b.data();a;a=a->Next) if (a->PhysicalAddressLength==6&&(a->IfType==IF_TYPE_ETHERNET_CSMACD||a->IfType==IF_TYPE_IEEE80211)) {
    char s[32]; const auto*m=a->PhysicalAddress; snprintf(s,sizeof s,"%02x:%02x:%02x:%02x:%02x:%02x",m[0],m[1],m[2],m[3],m[4],m[5]);
    hw["macs"].push_back(utf8(a->FriendlyName)+" "+s);
  }
  json sw=json::array(); std::set<std::string> have;
  programs(HKEY_LOCAL_MACHINE,KEY_WOW64_64KEY,have,sw); programs(HKEY_LOCAL_MACHINE,KEY_WOW64_32KEY,have,sw); programs(HKEY_CURRENT_USER,KEY_WOW64_64KEY,have,sw);
  return {{"hw",hw},{"sw",sw}};
}
// the warmest zone in °C; below 1: not known. many computers have none, or one that never changes
static double warmest() {
  PDH_HQUERY q=nullptr; PDH_HCOUNTER c=nullptr; double best=0;
  if (PdhOpenQueryW(nullptr,0,&q)!=ERROR_SUCCESS) return 0;
  if (PdhAddEnglishCounterW(q,L"\\Thermal Zone Information(*)\\Temperature",0,&c)==ERROR_SUCCESS&&PdhCollectQueryData(q)==ERROR_SUCCESS) {
    DWORD size=0,n=0;
    if (PdhGetFormattedCounterArrayW(c,PDH_FMT_DOUBLE,&size,&n,nullptr)==(PDH_STATUS)PDH_MORE_DATA) {
      std::vector<char> b(size); auto*v=(PDH_FMT_COUNTERVALUE_ITEM_W*)b.data();
      if (PdhGetFormattedCounterArrayW(c,PDH_FMT_DOUBLE,&size,&n,v)==ERROR_SUCCESS) for (DWORD i=0;i<n;i++) best=std::max(best,v[i].FmtValue.doubleValue-273.15);
    }
  }
  PdhCloseQuery(q);
  return best<150?best:0;
}
static void wear(json&b) {
  static const GUID BAT={0x72631e54,0x78A4,0x11d0,{0xbc,0xf7,0x00,0xaa,0x00,0xb7,0xb3,0x2a}};
  HDEVINFO d=SetupDiGetClassDevsW(&BAT,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);
  if (d==INVALID_HANDLE_VALUE) return;
  SP_DEVICE_INTERFACE_DATA i{}; i.cbSize=sizeof i;
  if (SetupDiEnumDeviceInterfaces(d,nullptr,&BAT,0,&i)) {
    DWORD n=0; SetupDiGetDeviceInterfaceDetailW(d,&i,nullptr,0,&n,nullptr);
    std::vector<char> v(n+sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)); auto*t=(SP_DEVICE_INTERFACE_DETAIL_DATA_W*)v.data(); t->cbSize=sizeof *t;
    if (n&&SetupDiGetDeviceInterfaceDetailW(d,&i,t,n,nullptr,nullptr)) {
      HANDLE h=CreateFileW(t->DevicePath,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
      if (h!=INVALID_HANDLE_VALUE) {
        BATTERY_QUERY_INFORMATION q{}; BATTERY_INFORMATION f{}; DWORD z=0,got=0;
        if (DeviceIoControl(h,IOCTL_BATTERY_QUERY_TAG,&z,sizeof z,&q.BatteryTag,sizeof q.BatteryTag,&got,nullptr)&&q.BatteryTag) {
          q.InformationLevel=BatteryInformation;
          if (DeviceIoControl(h,IOCTL_BATTERY_QUERY_INFORMATION,&q,sizeof q,&f,sizeof f,&got,nullptr)) {
            if (f.DesignedCapacity&&f.FullChargedCapacity) b["health"]=(int)std::min<double>(100,std::round(100.0*f.FullChargedCapacity/f.DesignedCapacity));
            if (f.CycleCount) b["cycles"]=f.CycleCount;
          }
        }
        CloseHandle(h);
      }
    }
  }
  SetupDiDestroyDeviceInfoList(d);
}
json look_health() {
  json j={{"up",GetTickCount64()/1000}};
  if (const double c=warmest();c>=1) j["temp"]=std::lround(c);
  SYSTEM_POWER_STATUS p{};
  if (GetSystemPowerStatus(&p)&&!(p.BatteryFlag&128)&&p.BatteryFlag!=255&&p.BatteryLifePercent<=100) j["bat"]={{"per",p.BatteryLifePercent},{"plug",p.ACLineStatus==1}}, wear(j["bat"]);
  return j;
}
