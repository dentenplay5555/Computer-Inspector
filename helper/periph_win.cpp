#include "periph.hpp"
#include <windows.h>
#include <winioctl.h>
#include <string>
#include <vector>
using json=nlohmann::json;
static const wchar_t*const KEEP=L"SOFTWARE\\Computer Inspector\\Devices";
static const wchar_t*const CONSENT=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\";
static const REGSAM W64=KEY_WOW64_64KEY;
struct val {std::wstring key,name; DWORD type; std::wstring text; DWORD num;};
static LSTATUS put(const val&v) {
  HKEY k; LSTATUS r=RegCreateKeyExW(HKEY_LOCAL_MACHINE,v.key.c_str(),0,nullptr,0,KEY_SET_VALUE|W64,nullptr,&k,nullptr); if (r) return r;
  r=v.type==REG_DWORD?RegSetValueExW(k,v.name.c_str(),0,REG_DWORD,(const BYTE*)&v.num,4):RegSetValueExW(k,v.name.c_str(),0,REG_SZ,(const BYTE*)v.text.c_str(),(DWORD)(v.text.size()+1)*2);
  RegCloseKey(k); return r;
}
// what was there: "d<number>", "s<text>" or "n" for nothing
static std::wstring get(const std::wstring&key,const std::wstring&name) {
  HKEY k; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,key.c_str(),0,KEY_QUERY_VALUE|W64,&k)) return L"n";
  wchar_t b[512]={}; DWORD n=sizeof b-2,t=0; const LSTATUS r=RegQueryValueExW(k,name.c_str(),nullptr,&t,(BYTE*)b,&n); RegCloseKey(k);
  if (r) return L"n";
  return t==REG_DWORD?L"d"+std::to_wstring(*(DWORD*)b):L"s"+std::wstring(b);
}
static LSTATUS off(const val&v) {
  const std::wstring id=v.key+L"|"+v.name;
  if (get(KEEP,id)==L"n") if (const LSTATUS r=put({KEEP,id,REG_SZ,get(v.key,v.name),0})) return r;      // kept first: it has to come back
  return put(v);
}
static LSTATUS back(const val&v) {
  const std::wstring id=v.key+L"|"+v.name; std::wstring was=get(KEEP,id); if (was==L"n"||was.size()<2) return 0;      // not ours
  was.erase(0,1); LSTATUS r=0; HKEY k;
  if (was[0]==L'n') {if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE,v.key.c_str(),0,KEY_SET_VALUE|W64,&k)) {r=RegDeleteValueW(k,v.name.c_str()); RegCloseKey(k); if (r==ERROR_FILE_NOT_FOUND) r=0;}}
  else if (was[0]==L'd') r=put({v.key,v.name,REG_DWORD,L"",(DWORD)wcstoul(was.c_str()+1,nullptr,10)});
  else r=put({v.key,v.name,REG_SZ,was.substr(1),0});
  if (!r&&!RegOpenKeyExW(HKEY_LOCAL_MACHINE,KEEP,0,KEY_SET_VALUE|W64,&k)) {RegDeleteValueW(k,id.c_str()); RegCloseKey(k);}
  return r;
}
static bool system_on_usb() {
  wchar_t w[MAX_PATH]={}; GetWindowsDirectoryW(w,MAX_PATH); const std::wstring d=std::wstring(L"\\\\.\\")+w[0]+L":";
  HANDLE h=CreateFileW(d.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr); if (h==INVALID_HANDLE_VALUE) return false;
  STORAGE_PROPERTY_QUERY q{}; q.PropertyId=StorageDeviceProperty; q.QueryType=PropertyStandardQuery; alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE b[1024]; DWORD n=0;
  const bool ok=DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof q,b,sizeof b,&n,nullptr); CloseHandle(h);
  return ok&&((STORAGE_DEVICE_DESCRIPTOR*)b)->BusType==BusTypeUsb;
}
static json one(bool on,const std::vector<val>&v) {
  LSTATUS bad=0; for (auto&x:v) {const LSTATUS r=on?back(x):off(x); if (r&&!bad) bad=r;}
  return {{"on",on},{"why",!bad?"":bad==ERROR_ACCESS_DENIED?"no permission":"failed ("+std::to_string(bad)+")"}};
}
json periph_apply(bool cam,bool mic,bool usb) {
  json r;
  r["cam"]=one(cam,{{std::wstring(CONSENT)+L"webcam",L"Value",REG_SZ,L"Deny",0}});
  r["mic"]=one(mic,{{std::wstring(CONSENT)+L"microphone",L"Value",REG_SZ,L"Deny",0}});
  const bool sys=!usb&&system_on_usb();
  std::vector<val> v;
  // removable disks, and phones and cameras that show their files
  for (const wchar_t*g:{L"{53f5630d-b6bf-11d0-94f2-00a0c91efb8b}",L"{6AC27878-A6FA-4155-BA85-F98F491D4F33}",L"{F33FDC04-D1AC-4E8E-9A30-19BBD4B108AE}"})
    for (const wchar_t*n:{L"Deny_Read",L"Deny_Write"}) v.push_back({std::wstring(L"SOFTWARE\\Policies\\Microsoft\\Windows\\RemovableStorageDevices\\")+g,n,REG_DWORD,L"",1});
  if (!sys) for (const wchar_t*s:{L"USBSTOR",L"UASPStor"}) if (get(std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\")+s,L"Start")!=L"n") v.push_back({std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\")+s,L"Start",REG_DWORD,L"",4});
  r["usb"]=one(usb,v);
  return r;
}
