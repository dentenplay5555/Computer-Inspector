#include "periph.hpp"
using json=nlohmann::json;
#ifdef __APPLE__
json periph_apply(bool cam,bool mic,bool usb) {
  auto one=[](bool on){return json{{"on",on},{"why",on?"":"not on macos"}};};
  return {{"cam",one(cam)},{"mic",one(mic)},{"usb",one(usb)}};
}
#else
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <unistd.h>
namespace fs=std::filesystem;
static const char*const CONF="/etc/modprobe.d/computer-inspector-devices.conf";
// does the system itself run from usb? then its driver has to stay
static bool on_usb(const std::string&dev,int deep=0) {
  std::error_code e; const fs::path p=fs::canonical("/sys/class/block/"+dev,e); if (e||deep>6) return false;
  if (p.string().find("/usb")!=std::string::npos) return true;
  for (fs::path q:{p,p.parent_path()}) if (fs::is_directory(q/"slaves",e)) for (auto&x:fs::directory_iterator(q/"slaves",e)) if (on_usb(x.path().filename(),deep+1)) return true;
  return false;
}
static bool system_on_usb() {
  std::ifstream f("/proc/self/mounts"); std::error_code e;
  for (std::string l;std::getline(f,l);) {
    std::istringstream s(l); std::string d,m; s>>d>>m;
    if (d.rfind("/dev/",0)!=0||!(m=="/"||m=="/boot"||m=="/boot/efi"||m=="/efi"||m=="/home"||m=="/usr"||m=="/var")) continue;
    if (on_usb(fs::canonical(d,e).filename())) return true;
  }
  return false;
}
static std::string off(const char*mod) {
  std::error_code e; const std::string p=std::string("/sys/module/")+mod;
  if (fs::exists(p,e)&&!fs::exists(p+"/initstate",e)) return "built into the system";
  if (fs::exists(p,e)) (void)!std::system((std::string("timeout 10 modprobe -r ")+mod+" >/dev/null 2>&1").c_str());
  return fs::exists(p,e)?"in use, from the next start on":"";
}
json periph_apply(bool cam,bool mic,bool usb) {
  json r={{"cam",{{"on",cam},{"why",""}}},{"mic",{{"on",mic},{"why",mic?"":"by the agent"}}},{"usb",{{"on",usb},{"why",""}}}};
  if (!usb&&system_on_usb()) {r["usb"]["why"]="the system runs from usb"; usb=true;}
  std::error_code e; std::string want,have;
  if (!cam) want+="install uvcvideo /bin/false\n";
  if (!usb) want+="install uas /bin/false\ninstall usb_storage /bin/false\n";
  if (!want.empty()) want="# Computer Inspector: turned off in the dashboard. Turning it on there removes this\n"+want;
  {std::ifstream f(CONF); std::stringstream s; s<<f.rdbuf(); have=s.str();}
  if (want!=have) {
    bool ok;
    if (want.empty()) ok=fs::remove(CONF,e);
    else {std::ofstream f(CONF,std::ios::trunc); f<<want; ok=(bool)f.flush();}
    if (!ok) {for (const char*k:{"cam","usb"}) if (r[k]["why"]=="") r[k]["why"]="no permission"; return r;}
    if (cam&&have.find("uvcvideo")!=std::string::npos) (void)!std::system("timeout 10 modprobe uvcvideo >/dev/null 2>&1");
  }
  if (!cam) r["cam"]["why"]=off("uvcvideo");
  if (!usb) {const std::string a=off("uas"),b=off("usb_storage"); r["usb"]["why"]=a.empty()?b:a;}
  return r;
}
#endif
