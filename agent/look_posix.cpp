// look.hpp on linux (/proc, /sys, ss) and macos (ps, nettop, system_profiler). programs are started
// directly, without a shell; only the server's address from the command line is ever an argument
#include "look.hpp"
#include "launch.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <ifaddrs.h>
#include <map>
#include <net/if.h>
#include <netdb.h>
#include <poll.h>
#include <pwd.h>
#include <set>
#include <spawn.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <sys/sysctl.h>
#include <net/if_dl.h>
#endif
using json=nlohmann::json;
namespace fs=std::filesystem;
extern char** environ;
namespace {
using clk=std::chrono::steady_clock;
double secs(clk::time_point a) {return std::chrono::duration<double>(clk::now()-a).count();}
double r1(double x) {return std::round(x*10)/10;}
// what a program prints; ended after the time is up. "" also when it is not there
std::string out_of(const std::vector<std::string>&args,int max_s=8,size_t max=4<<20) {
  int p[2];
  if (pipe(p)!=0) return "";
  fcntl(p[0],F_SETFD,FD_CLOEXEC); fcntl(p[1],F_SETFD,FD_CLOEXEC);
  std::vector<char*> av; for (auto&a:args) av.push_back(const_cast<char*>(a.c_str())); av.push_back(nullptr);
  std::vector<char*> ev; static char c[]="LC_ALL=C";
  for (char**e=environ;*e;e++) if (strncmp(*e,"LC_",3)&&strncmp(*e,"LANG",4)) ev.push_back(*e);
  ev.push_back(c); ev.push_back(nullptr);
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
  posix_spawn_file_actions_adddup2(&fa,p[1],1);
  posix_spawn_file_actions_addopen(&fa,2,"/dev/null",O_WRONLY,0);
  pid_t pid=0; const int rc=posix_spawnp(&pid,av[0],&fa,nullptr,av.data(),ev.data());
  posix_spawn_file_actions_destroy(&fa); close(p[1]);
  std::string s;
  if (rc==0) {
    const auto t=clk::now(); char b[8192];
    for (;;) {
      const int left=(int)((max_s-secs(t))*1000);
      pollfd f{p[0],POLLIN,0};
      if (left<=0||s.size()>max||poll(&f,1,left)<=0) {kill(pid,SIGKILL); break;}
      const ssize_t n=read(p[0],b,sizeof b);
      if (n<=0) break;
      s.append(b,(size_t)n);
    }
    int st=0; waitpid(pid,&st,0);
  }
  close(p[0]);
  return s;
}
std::vector<std::string> lines(const std::string&s) {std::vector<std::string> v; std::istringstream i(s); for (std::string l;std::getline(i,l);) v.push_back(l); return v;}
std::string trim(const std::string&s) {const size_t a=s.find_first_not_of(" \t\r\n"),b=s.find_last_not_of(" \t\r\n"); return a==std::string::npos?"":s.substr(a,b-a+1);}
std::string base(const std::string&p) {const size_t c=p.rfind('/'); return c==std::string::npos?p:p.substr(c+1);}
[[maybe_unused]] std::string text_of(const std::string&path) {std::ifstream f(path); std::stringstream s; if (f) s<<f.rdbuf(); return trim(s.str());}
struct seen {std::string name,path; int64_t start=0; double cpu=0,ram=0; uint64_t rx=0,tx=0; int conns=0; bool bytes=false;};   // cpu: s, ram: MB, start: ms
int64_t now_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}

#ifdef __APPLE__
// "1-02:03:04.56", "3:04.56": days, hours, minutes, seconds
double span(const std::string&s) {
  double d=0,t=0; std::string r=s;
  if (const size_t c=r.find('-');c!=std::string::npos) {d=atof(r.c_str()); r=r.substr(c+1);}
  std::istringstream i(r); for (std::string p;std::getline(i,p,':');) t=t*60+atof(p.c_str());
  return d*86400+t;
}
std::map<int,seen> all() {
  std::map<int,seen> m; const int64_t now=now_ms();
  for (auto&l:lines(out_of({"/bin/ps","-axo","pid=,rss=,time=,etime=,comm="}))) {
    std::istringstream i(l); int pid=0; double kb=0; std::string t,e,path;
    if (!(i>>pid>>kb>>t>>e)) continue;
    std::getline(i,path); path=trim(path);
    if (pid<=0||path.empty()) continue;
    seen&s=m[pid]; s.path=path[0]=='/'?path:""; s.name=base(path); s.ram=kb/1024; s.cpu=span(t); s.start=now-(int64_t)(span(e)*1000);
  }
  // "Google Chrome H.812,1234,5678,": name.pid, bytes in, bytes out
  for (auto&l:lines(out_of({"/usr/bin/nettop","-P","-L","1","-x","-n","-J","bytes_in,bytes_out"}))) {
    const size_t c=l.find(','),d=c==std::string::npos?c:l.rfind('.',c);
    if (d==std::string::npos) continue;
    const auto s=m.find(atoi(l.c_str()+d+1)); if (s==m.end()) continue;
    unsigned long long a=0,b=0;
    if (sscanf(l.c_str()+c,",%llu,%llu",&a,&b)==2) {s->second.rx=a; s->second.tx=b; s->second.bytes=true;}
  }
  return m;
}
#else
std::map<int,seen> all() {
  static const long hz=sysconf(_SC_CLK_TCK),page=sysconf(_SC_PAGESIZE);
  static const int64_t boot=[]{std::ifstream f("/proc/stat"); for (std::string l;std::getline(f,l);) if (l.rfind("btime ",0)==0) return (int64_t)atoll(l.c_str()+6)*1000; return (int64_t)0;}();
  std::map<int,seen> m; std::error_code ec;
  for (fs::directory_iterator d("/proc",ec),e;!ec&&d!=e;d.increment(ec)) {
    const int pid=atoi(d->path().filename().c_str()); if (pid<=0) continue;
    const std::string at="/proc/"+std::to_string(pid),st=text_of(at+"/stat");
    const size_t o=st.find('('),c=st.rfind(')'); if (o==std::string::npos||c==std::string::npos) continue;
    std::istringstream i(st.substr(c+1)); std::vector<std::string> f; for (std::string x;i>>x;) f.push_back(x);
    if (f.size()<22||f[0]=="Z"||f[1]=="2"||pid==2) continue;         // ended, or a part of the kernel
    seen&s=m[pid]; char b[4096]; const ssize_t n=readlink((at+"/exe").c_str(),b,sizeof b);
    if (n>0) s.path.assign(b,(size_t)n);
    s.name=st.substr(o+1,c-o-1); if (!s.path.empty()&&base(s.path).rfind(s.name,0)==0) s.name=base(s.path);    // the kernel keeps 15 letters
    s.cpu=(atof(f[11].c_str())+atof(f[12].c_str()))/hz; s.start=boot+(int64_t)(atof(f[19].c_str())/hz*1000); s.ram=atof(f[21].c_str())*page/1048576;
  }
  // one line for each connection, users:(("firefox",pid=812,fd=9)) ... bytes_sent:1 bytes_received:2
  for (auto&l:lines(out_of({"ss","-tinpHO","state","established"}))) {
    const size_t p=l.find("pid="); if (p==std::string::npos) continue;
    const auto s=m.find(atoi(l.c_str()+p+4)); if (s==m.end()) continue;
    const auto v=[&](const char*k){const size_t q=l.find(k); return q==std::string::npos?0ull:strtoull(l.c_str()+q+strlen(k),nullptr,10);};
    s->second.conns++; s->second.tx+=v(" bytes_sent:"); s->second.rx+=v(" bytes_received:"); s->second.bytes=true;
  }
  return m;
}
#endif
json ping(const char*to,const std::string&host) {
  if (host.empty()) return ping_say(to,host,0,{});
#ifdef __APPLE__
  const std::string o=out_of({"/sbin/ping","-n","-c","10","-i","0.2","-W","800","-t","4","--",host},6);
#else
  const std::string o=out_of({"ping","-n","-c","10","-i","0.2","-W","1","-w","4","--",host},6);
#endif
  std::vector<double> ms;
  for (size_t p=0;(p=o.find("time=",p))!=std::string::npos;) ms.push_back(atof(o.c_str()+(p+=5)));
  json j=ping_say(to,host,10,ms);
  if (o.empty()) {j["sent"]=0; j["why"]="no-ping";}        // the program is missing here
  return j;
}
std::string gateway() {
#ifdef __APPLE__
  for (auto&l:lines(out_of({"/sbin/route","-n","get","default"}))) if (const size_t c=l.find("gateway:");c!=std::string::npos) return trim(l.substr(c+8));
#else
  std::ifstream f("/proc/net/route"); std::string best; long low=-1;
  for (std::string l;std::getline(f,l);) {
    std::istringstream i(l); std::string n,d,g,fl,rc,us,me; i>>n>>d>>g>>fl>>rc>>us>>me;
    if (d!="00000000"||g=="00000000"||g.size()!=8) continue;
    if (low<0||atol(me.c_str())<low) {low=atol(me.c_str()); in_addr a; a.s_addr=(in_addr_t)strtoul(g.c_str(),nullptr,16); best=inet_ntoa(a);}
  }
  return best;
#endif
  return "";
}
#ifdef __APPLE__
std::string str(CFTypeRef v) {
  char b[512];
  return v&&CFGetTypeID(v)==CFStringGetTypeID()&&CFStringGetCString((CFStringRef)v,b,sizeof b,kCFStringEncodingUTF8)?b:"";
}
// device -> its name in the settings: "en0" -> "Wi-Fi"
std::map<std::string,std::string> ports() {
  std::map<std::string,std::string> m; std::string n;
  for (auto&l:lines(out_of({"/usr/sbin/networksetup","-listallhardwareports"}))) {
    if (l.rfind("Hardware Port: ",0)==0) n=l.substr(15);
    else if (l.rfind("Device: ",0)==0) m[l.substr(8)]=n;
  }
  return m;
}
#endif
}
json look_procs() {
  auto t=clk::now(); const auto a=all(); const double lag=secs(t);
  t=clk::now(); std::this_thread::sleep_for(std::chrono::milliseconds(2000));
  const auto b=all(); const double s=secs(t)-(secs(t)-2)/2+lag/2;      // both take about as long
  const int cores=std::max(1u,std::thread::hardware_concurrency());
  json out=json::array();
  for (auto&[pid,p]:b) {
    const auto w=a.find(pid); const bool same=w!=a.end()&&w->second.name==p.name;
    json j={{"pid",pid},{"name",p.name},{"path",p.path},{"start",p.start},{"ram",r1(p.ram)}};
    j["cpu"]=same?r1(std::min(100.0,std::max(0.0,(p.cpu-w->second.cpu)/s/cores*100))):0.0;
    if (p.conns) j["conns"]=p.conns;
    if (p.bytes&&same&&w->second.bytes) {
      j["rx"]=r1((p.rx>w->second.rx?p.rx-w->second.rx:0)/1024.0/s); j["tx"]=r1((p.tx>w->second.tx?p.tx-w->second.tx:0)/1024.0/s);
    }
    if (pid==(int)getpid()) j["own"]=true;
    out.push_back(j);
  }
  return out;
}
json look_net(const std::string&server) {
  json j={{"ifs",json::array()}}; std::map<std::string,json> m;
#ifdef __APPLE__
  const auto names=ports();
#endif
  ifaddrs*f=nullptr;
  if (getifaddrs(&f)==0) for (auto*i=f;i;i=i->ifa_next) {
    if (i->ifa_flags&IFF_LOOPBACK) continue;
    json&x=m[i->ifa_name]; x["up"]=(i->ifa_flags&IFF_UP)&&(i->ifa_flags&IFF_RUNNING);
    if (!x.contains("ip")) x["ip"]="";
    if (i->ifa_addr&&i->ifa_addr->sa_family==AF_INET) {char s[64]=""; inet_ntop(AF_INET,&((sockaddr_in*)i->ifa_addr)->sin_addr,s,sizeof s); x["ip"]=s;}
  }
  if (f) freeifaddrs(f);
  for (auto&[n,x]:m) {
#ifdef __APPLE__
    const auto p=names.find(n); if (p==names.end()&&x["ip"]=="") continue;       // the system's own
    const std::string label=p==names.end()?"":p->second;
    x["name"]=label.empty()||label.find("("+n+")")!=std::string::npos?(label.empty()?n:label):label+" ("+n+")";
    x["kind"]=label=="Wi-Fi"?"wifi":label.find("Thunderbolt")==std::string::npos&&n.rfind("en",0)==0?"cable":"other";     // also usb adapters, by their chip's name
    if (x["ip"]=="") x["up"]=false;                                              // "running" without a cable
#else
    const std::string at="/sys/class/net/"+n; std::error_code ec; const bool hard=fs::exists(at+"/device",ec);
    x["name"]=n; x["kind"]=fs::exists(at+"/wireless",ec)?"wifi":hard?"cable":"other";
    if (const int v=atoi(text_of(at+"/speed").c_str());v>0) x["mbps"]=v;
#endif
    if (j["ifs"].size()<20) j["ifs"].push_back(x);
  }
  const std::string g=gateway(); j["gateway"]=g;
  json a,b,c; std::thread t1([&]{a=ping("gateway",g);}),t2([&]{b=ping("server",server);}),t3([&]{c=ping("internet","1.1.1.1");});
  const auto t=clk::now(); addrinfo h{},*r=nullptr; h.ai_family=AF_INET; h.ai_socktype=SOCK_STREAM;
  const bool ok=getaddrinfo("example.com",nullptr,&h,&r)==0&&r; const double ms=r1(secs(t)*1000);
  if (r) freeaddrinfo(r);
  t1.join(); t2.join(); t3.join();
  j["pings"]=json::array({a,b,c}); j["dns"]={{"ok",ok},{"name","example.com"},{"ms",ms}};
  return j;
}
json look_topo() {
  json j={{"topo",true},{"seen",json::array()},{"dns",json::array()}}; const std::string g=gateway(); j["gw"]=g;
  in_addr ga{}; const bool has=inet_pton(AF_INET,g.c_str(),&ga)==1; std::string dev;
  ifaddrs*f=nullptr;
  if (getifaddrs(&f)==0) for (auto*i=f;i;i=i->ifa_next) {
    if (!has||!i->ifa_addr||!i->ifa_netmask||i->ifa_addr->sa_family!=AF_INET||i->ifa_flags&IFF_LOOPBACK||!(i->ifa_flags&IFF_UP)) continue;
    const uint32_t a=ntohl(((sockaddr_in*)i->ifa_addr)->sin_addr.s_addr),m=ntohl(((sockaddr_in*)i->ifa_netmask)->sin_addr.s_addr);
    if (!m||(a&m)!=(ntohl(ga.s_addr)&m)) continue;
    char s[64]=""; inet_ntop(AF_INET,&((sockaddr_in*)i->ifa_addr)->sin_addr,s,sizeof s); int n=0; for (uint32_t x=m;x;x<<=1) n++;
    dev=i->ifa_name; j["ip"]=s; j["len"]=n; break;
  }
#ifdef __APPLE__
  for (auto*i=f;i&&!dev.empty();i=i->ifa_next) if (dev==i->ifa_name&&i->ifa_addr&&i->ifa_addr->sa_family==AF_LINK) {
    auto*d=(sockaddr_dl*)i->ifa_addr; if (d->sdl_alen==6) {const auto*b=(const unsigned char*)LLADDR(d); char s[20]; snprintf(s,sizeof s,"%02x:%02x:%02x:%02x:%02x:%02x",b[0],b[1],b[2],b[3],b[4],b[5]); j["mac"]=s;}
    if (i->ifa_data) if (const uint64_t v=((if_data*)i->ifa_data)->ifi_baudrate/1000000;v>0) j["mbps"]=v;
  }
#endif
  if (f) freeifaddrs(f);
  if (dev.empty()) return j;                                 // only a tunnel, or no network
  const json p=ping("gateway",g); j["gwok"]=p["got"]!=0||p["sent"]==0;      // also makes the system look its address up
#ifdef __APPLE__
  const auto names=ports(); const auto n=names.find(dev); const std::string label=n==names.end()?"":n->second;
  j["kind"]=label=="Wi-Fi"?"wifi":label.empty()||label.find("Thunderbolt")!=std::string::npos?"other":"cable"; if (j["kind"]!="cable") j.erase("mbps");
  // newer systems hide the own address and the neighbours from programs that may not see the local network
  if (j.value("mac","02:00:00:00:00:00")=="02:00:00:00:00:00") {const std::string o=out_of({"/usr/sbin/networksetup","-getmacaddress",dev}); const size_t c=o.find("Address: "); j["mac"]=c==std::string::npos?"":o.substr(c+9,17);}
  for (auto&l:lines(out_of({"/usr/sbin/arp","-an"}))) {
    const size_t a=l.find('('),b=l.find(") at "),c=l.find(" on "+dev+" "); if (a==std::string::npos||b==std::string::npos||c==std::string::npos||c<b+5||j["seen"].size()>=300) continue;
    const std::string ip=l.substr(a+1,b-a-1),mac=l.substr(b+5,c-b-5); if (mac.find(':')==std::string::npos) continue;
#else
  const std::string at="/sys/class/net/"+dev; std::error_code ec; j["mac"]=trim(text_of(at+"/address"));
  j["kind"]=fs::exists(at+"/wireless",ec)?"wifi":fs::exists(at+"/device",ec)?"cable":"other";
  if (const int v=atoi(text_of(at+"/speed").c_str());v>0&&j["kind"]=="cable") j["mbps"]=v;
  if (j["kind"]=="wifi") {
    for (auto&l:lines(out_of({"iw","dev",dev,"link"},4))) {if (l.rfind("Connected to ",0)==0) j["ap"]=l.substr(13,17); else if (const size_t c=l.find("SSID: ");c!=std::string::npos) j["ssid"]=l.substr(c+6);}
    if (!j.contains("ap")) for (auto&l:lines(out_of({"nmcli","-t","-f","ACTIVE,SSID,BSSID","device","wifi","list","ifname",dev,"--rescan","no"},4)))
      if (l.rfind("yes:",0)==0&&l.size()>=27) {std::string m=l.substr(l.size()-22); m.erase(std::remove(m.begin(),m.end(),'\\'),m.end()); j["ap"]=m; j["ssid"]=l.substr(4,l.size()-27);}
  }
  std::istringstream arp(text_of("/proc/net/arp"));
  for (std::string l;std::getline(arp,l);) {
    std::istringstream s(l); std::string ip,type,flags,mac,mask,on; s>>ip>>type>>flags>>mac>>mask>>on; if (on!=dev||flags=="0x0"||j["seen"].size()>=300) continue;
#endif
    if (ip==g) j["gwmac"]=mac;
    j["seen"].push_back({ip,mac});
  }
  std::string rc=text_of("/etc/resolv.conf"); if (rc.find("127.0.0.53")!=std::string::npos) if (const std::string r=text_of("/run/systemd/resolve/resolv.conf");!r.empty()) rc=r;
  for (auto&l:lines(rc)) if (l.rfind("nameserver ",0)==0&&j["dns"].size()<4) j["dns"].push_back(trim(l.substr(11)));
  return j;
}
json look_inv() {
  json hw={{"cores",std::thread::hardware_concurrency()},{"disks",json::array()},{"macs",json::array()}},sw=json::array();
#ifdef __APPLE__
  const json p=json::parse(out_of({"/usr/sbin/system_profiler","-json","SPHardwareDataType","SPDisplaysDataType","SPNVMeDataType","SPSerialATADataType"},25),nullptr,false);
  const auto s=[](const json&o,const char*k){return o.is_object()&&o.contains(k)&&o[k].is_string()?o[k].get<std::string>():std::string();};
  if (p.is_object()) {
    if (p.contains("SPHardwareDataType")&&!p["SPHardwareDataType"].empty()) {
      const json&h=p["SPHardwareDataType"][0];
      hw["model"]=s(h,"machine_name")+" ("+s(h,"machine_model")+")"; hw["serial"]=s(h,"serial_number"); hw["bios"]=s(h,"boot_rom_version");
      const std::string c=s(h,"chip_type"); hw["cpu"]=c.empty()?s(h,"cpu_type"):c;
    }
    std::string g; if (p.contains("SPDisplaysDataType")) for (auto&d:p["SPDisplaysDataType"]) {const std::string n=s(d,"sppci_model"); if (!n.empty()) g+=(g.empty()?"":", ")+n;}
    hw["gpu"]=g;
    for (const char*k:{"SPNVMeDataType","SPSerialATADataType"}) if (p.contains(k)) for (auto&c:p[k]) if (c.contains("_items")) for (auto&d:c["_items"])
      if (d.contains("size_in_bytes")) hw["disks"].push_back({{"name",s(d,"_name")},{"size",d["size_in_bytes"]}});
  }
  hw["maker"]="Apple"; hw["os"]="macOS "+trim(out_of({"/usr/bin/sw_vers","-productVersion"}));
  {char b[256]; size_t n=sizeof b; if (sysctlbyname("machdep.cpu.brand_string",b,&n,nullptr,0)==0) hw["cpu"]=std::string(b);}
  {uint64_t v=0; size_t n=sizeof v; if (sysctlbyname("hw.memsize",&v,&n,nullptr,0)==0) hw["ram"]=v/1048576;}
  std::string port;
  for (auto&l:lines(out_of({"/usr/sbin/networksetup","-listallhardwareports"}))) {
    if (l.rfind("Hardware Port: ",0)==0) port=l.substr(15);
    else if (l.rfind("Ethernet Address: ",0)==0&&port.find("Thunderbolt")==std::string::npos) hw["macs"].push_back(port+" "+l.substr(18));
  }
  for (auto&a:installed_apps()) {
    if (sw.size()>=4000) break;
    std::string v;
    if (CFURLRef u=CFURLCreateFromFileSystemRepresentation(nullptr,(const UInt8*)a.key.data(),(CFIndex)a.key.size(),true)) {
      if (CFDictionaryRef d=CFBundleCopyInfoDictionaryInDirectory(u)) {v=str(CFDictionaryGetValue(d,CFSTR("CFBundleShortVersionString"))); CFRelease(d);}
      CFRelease(u);
    }
    sw.push_back({{"name",a.name.substr(0,200)},{"ver",v.substr(0,60)},{"by",a.key.rfind("/System/",0)==0?"Apple":""}});
  }
#else
  const std::string dmi="/sys/class/dmi/id/";
  hw["maker"]=text_of(dmi+"sys_vendor"); hw["model"]=text_of(dmi+"product_name"); hw["board"]=text_of(dmi+"board_name"); hw["bios"]=text_of(dmi+"bios_version");
  if (const std::string s=text_of(dmi+"product_serial");!s.empty()) hw["serial"]=s;      // only root may read it
  for (auto&l:lines(text_of("/proc/cpuinfo"))) if (l.rfind("model name",0)==0) {hw["cpu"]=trim(l.substr(l.find(':')+1)); break;}
  for (auto&l:lines(text_of("/proc/meminfo"))) if (l.rfind("MemTotal:",0)==0) hw["ram"]=atoll(l.c_str()+9)/1024;
  for (auto&l:lines(text_of("/etc/os-release"))) if (l.rfind("PRETTY_NAME=",0)==0) {std::string n=l.substr(12); n.erase(std::remove(n.begin(),n.end(),'"'),n.end()); hw["os"]=n;}
  std::string g; for (auto&l:lines(out_of({"lspci"}))) for (const char*k:{"VGA compatible controller: ","3D controller: ","Display controller: "}) if (const size_t c=l.find(k);c!=std::string::npos) g+=(g.empty()?"":", ")+l.substr(c+strlen(k));
  hw["gpu"]=g;
  std::error_code ec;
  for (auto&d:fs::directory_iterator("/sys/block",ec)) {
    const std::string at=d.path().string(); if (!fs::exists(at+"/device",ec)) continue;
    const uint64_t n=strtoull(text_of(at+"/size").c_str(),nullptr,10)*512;
    if (n) hw["disks"].push_back({{"name",text_of(at+"/device/model")},{"size",n}});
  }
  for (auto&d:fs::directory_iterator("/sys/class/net",ec)) if (fs::exists(d.path()/"device",ec)) hw["macs"].push_back(d.path().filename().string()+" "+text_of((d.path()/"address").string()));
  const auto add=[&](const std::string&n,const std::string&v,const char*by){if (!n.empty()&&sw.size()<4000) sw.push_back({{"name",n.substr(0,200)},{"ver",v.substr(0,60)},{"by",by}});};
  std::string o; const char*by="";
  if (!(o=out_of({"pacman","-Q"})).empty()) by="pacman";
  else if (!(o=out_of({"dpkg-query","-W","-f","${Package} ${Version}\n"})).empty()) by="dpkg";
  else if (!(o=out_of({"rpm","-qa","--qf","%{NAME} %{VERSION}\n"})).empty()) by="rpm";
  for (auto&l:lines(o)) {const size_t c=l.find(' '); add(l.substr(0,c),c==std::string::npos?"":l.substr(c+1),by);}
  for (auto&l:lines(out_of({"flatpak","list","--app","--columns=name,version"}))) {const size_t c=l.find('\t'); add(l.substr(0,c),c==std::string::npos?"":l.substr(c+1),"flatpak");}
#endif
  return {{"hw",hw},{"sw",sw}};
}
json look_health() {
  json j=json::object();
#ifdef __APPLE__
  timeval tv{}; size_t n=sizeof tv; if (sysctlbyname("kern.boottime",&tv,&n,nullptr,0)==0) j["up"]=(int64_t)(now_ms()/1000-tv.tv_sec);
  // some keys are lines of their own, some are inside "BatteryData": "Key" = 1, "Key"=1
  const std::string o=out_of({"/usr/sbin/ioreg","-rw0","-c","AppleSmartBattery"},4);
  const auto v=[&](const char*k){
    for (const char*e:{"\" = ","\"="}) {const std::string q="\""+std::string(k)+e; if (const size_t c=o.find(q);c!=std::string::npos) return o.substr(c+q.size(),o.find_first_of(",}\n",c+q.size())-c-q.size());}
    return std::string();
  };
  const auto num=[&](const char*k){return atof(v(k).c_str());};
  if (const double max=num("MaxCapacity");max>0) {
    json b={{"per",(int)std::lround(std::min(100.0,100*num("CurrentCapacity")/max))},{"plug",v("ExternalConnected")=="Yes"}};
    double full=num("NominalChargeCapacity"); if (full<=0) full=num("FullChargeCapacity"); if (full<=0) full=num("AppleRawMaxCapacity");
    if (const double d=num("DesignCapacity");d>0&&full>0) b["health"]=(int)std::lround(std::min(100.0,100*full/d));
    if (const double c=num("CycleCount");c>0) b["cycles"]=(int)c;
    j["bat"]=b;
  }
#else
  j["up"]=(int64_t)atof(text_of("/proc/uptime").c_str());
  std::error_code ec; double cpu=-1,other=-1;
  for (auto&d:fs::directory_iterator("/sys/class/hwmon",ec)) {
    const std::string n=text_of((d.path()/"name").string()); const bool own=n=="coretemp"||n=="k10temp"||n=="zenpower"||n=="cpu_thermal";
    if (!own&&n!="acpitz") continue;
    std::error_code e2;
    for (auto&f:fs::directory_iterator(d.path(),e2)) {
      const std::string k=f.path().filename().string();
      if (k.rfind("temp",0)!=0||k.size()<6||k.compare(k.size()-6,6,"_input")!=0) continue;
      const double c=atof(text_of(f.path().string()).c_str())/1000; if (c>0&&c<150) {double&to=own?cpu:other; to=std::max(to,c);}
    }
  }
  if (cpu>0||other>0) j["temp"]=std::lround(cpu>0?cpu:other);
  for (auto&d:fs::directory_iterator("/sys/class/power_supply",ec)) {
    const std::string at=d.path().string()+"/";
    if (text_of(at+"type")!="Battery"||text_of(at+"scope")=="Device") continue;        // a mouse has one too
    json b={{"per",atoi(text_of(at+"capacity").c_str())},{"plug",text_of(at+"status")!="Discharging"}};
    for (const char*k:{"charge","energy"}) {const double full=atof(text_of(at+k+"_full").c_str()),was=atof(text_of(at+k+"_full_design").c_str()); if (full>0&&was>0) {b["health"]=(int)std::lround(std::min(100.0,100*full/was)); break;}}
    if (const int c=atoi(text_of(at+"cycle_count").c_str());c>0) b["cycles"]=c;
    j["bat"]=b; break;
  }
#endif
  return j;
}
