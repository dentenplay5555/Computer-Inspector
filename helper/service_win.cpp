#include "service.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <algorithm>

namespace {
std::wstring wide(const std::string&s) {
  const int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0');
  if (n>0) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
std::string utf8(const std::wstring&w) {
  const int n=WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);
  std::string s(n>0?n:0,'\0');
  if (n>0) WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),&s[0],n,nullptr,nullptr);
  return s;
}
struct sc {
  SC_HANDLE h;
  explicit sc(SC_HANDLE x):h(x) {}
  sc(const sc&)=delete; sc&operator=(const sc&)=delete;
  ~sc() {if (h) CloseServiceHandle(h);}
};
std::string say(DWORD e) {
  switch (e) {
    case ERROR_ACCESS_DENIED: return "no permission";
    case ERROR_SERVICE_DOES_NOT_EXIST: return "unknown service";
    case ERROR_SERVICE_DISABLED: return "it is switched off";
    case ERROR_SERVICE_REQUEST_TIMEOUT: case ERROR_SERVICE_CANNOT_ACCEPT_CTRL: return "it does not answer";
    case ERROR_INVALID_SERVICE_CONTROL: return "it cannot be stopped";
    case ERROR_SERVICE_DEPENDENCY_FAIL: case ERROR_SERVICE_DEPENDENCY_DELETED: return "a service it needs does not run";
    case ERROR_SERVICE_LOGON_FAILED: return "its account cannot sign in";
  }
  return "Windows error "+std::to_string(e);
}
bool keep(const std::wstring&id) {
  for (const wchar_t*k:{L"ComputerInspectorHelper",L"ComputerInspectorGuard",L"RpcSs",L"RpcEptMapper",L"DcomLaunch",L"LSM",L"SamSs",L"PlugPlay",L"Power",L"ProfSvc",
      L"gpsvc",L"EventLog",L"BrokerInfrastructure",L"SystemEventsBroker",L"CoreMessagingRegistrar",L"Schedule",L"UserManager",L"StateRepository",L"BFE",L"mpssvc",L"WinDefend",
      L"Dhcp",L"Dnscache",L"NlaSvc",L"nsi",L"netprofm",L"Netman",L"Wcmsvc",L"WlanSvc",L"dot3svc",L"LanmanWorkstation",L"CryptSvc",L"TrustedInstaller",L"AppXSvc"})
    if (!_wcsicmp(id.c_str(),k)) return true;
  return false;
}
// waits while it is on its way. the last state, 0 when it cannot be asked
DWORD settle(SC_HANDLE h,DWORD want,DWORD&exit_code) {
  SERVICE_STATUS_PROCESS s{}; DWORD n=0; exit_code=0;
  for (int i=0;i<100;i++) {
    if (!QueryServiceStatusEx(h,SC_STATUS_PROCESS_INFO,(LPBYTE)&s,sizeof s,&n)) return 0;
    if (s.dwCurrentState==want||(want==SERVICE_RUNNING&&s.dwCurrentState==SERVICE_STOPPED)) break;
    Sleep(250);
  }
  exit_code=s.dwWin32ExitCode;
  return s.dwCurrentState;
}
std::string stop(SC_HANDLE h) {
  SERVICE_STATUS s{};
  if (!ControlService(h,SERVICE_CONTROL_STOP,&s)) {
    const DWORD e=GetLastError();
    if (e==ERROR_SERVICE_NOT_ACTIVE) return "";
    if (e==ERROR_DEPENDENT_SERVICES_RUNNING) {  // say which, as they would stop too
      DWORD n=0,k=0; EnumDependentServicesW(h,SERVICE_ACTIVE,nullptr,0,&n,&k);
      std::vector<BYTE> b(n+1); std::string who;
      if (EnumDependentServicesW(h,SERVICE_ACTIVE,(LPENUM_SERVICE_STATUSW)b.data(),n,&n,&k))
        for (DWORD i=0;i<k&&i<5;i++) who+=(i?", ":"")+utf8(((LPENUM_SERVICE_STATUSW)b.data())[i].lpServiceName);
      return "needed by "+who;
    }
    return say(e);
  }
  DWORD x; return settle(h,SERVICE_STOPPED,x)==SERVICE_STOPPED?"":"it is still stopping";
}
std::string start(SC_HANDLE h) {
  if (!StartServiceW(h,0,nullptr)&&GetLastError()!=ERROR_SERVICE_ALREADY_RUNNING) return say(GetLastError());
  DWORD x; const DWORD s=settle(h,SERVICE_RUNNING,x);
  return s==SERVICE_RUNNING?"":s==SERVICE_STOPPED?(x?"it ended at once ("+std::to_string(x)+")":"it ended by itself, some do when there is nothing to do"):"it is still starting";
}
}

std::vector<service> service_list(std::string&why) {
  std::vector<service> v;
  sc m(OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|SC_MANAGER_ENUMERATE_SERVICE));
  if (!m.h) {why=say(GetLastError()); return v;}
  DWORD n=0,k=0,at=0;
  EnumServicesStatusExW(m.h,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_STATE_ALL,nullptr,0,&n,&k,&at,nullptr);
  std::vector<BYTE> b(n+65536); at=0;
  if (!EnumServicesStatusExW(m.h,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_STATE_ALL,b.data(),(DWORD)b.size(),&n,&k,&at,nullptr)) {why=say(GetLastError()); return v;}
  const auto*e=reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW*>(b.data());
  for (DWORD i=0;i<k;i++) {
    const auto&s=e[i].ServiceStatusProcess;
    service x; x.id=utf8(e[i].lpServiceName); x.name=utf8(e[i].lpDisplayName); x.keep=keep(e[i].lpServiceName);
    x.state=s.dwCurrentState==SERVICE_RUNNING||s.dwCurrentState==SERVICE_PAUSED?"on":s.dwCurrentState!=SERVICE_STOPPED?"busy":"off";
    sc h(OpenServiceW(m.h,e[i].lpServiceName,SERVICE_QUERY_CONFIG));
    DWORD q=0; std::vector<BYTE> c(8192);
    if (h.h&&QueryServiceConfigW(h.h,(LPQUERY_SERVICE_CONFIGW)c.data(),(DWORD)c.size(),&q)) {
      const DWORD t=((LPQUERY_SERVICE_CONFIGW)c.data())->dwStartType;
      x.start=t==SERVICE_DISABLED?"off":t==SERVICE_DEMAND_START?"manual":"auto";
    }
    if (x.state=="off"&&x.start=="auto"&&s.dwWin32ExitCode&&s.dwWin32ExitCode!=ERROR_SERVICE_NEVER_STARTED) x.state="failed";
    v.push_back(std::move(x));
  }
  return v;
}
std::string service_do(const std::string&id,const std::string&what) {
  const std::wstring w=wide(id);
  if (keep(w)&&what!="start"&&what!="auto") return "it has to keep running";
  sc m(OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT));
  if (!m.h) return say(GetLastError());
  const bool set=what=="auto"||what=="manual"||what=="off";
  sc h(OpenServiceW(m.h,w.c_str(),set?SERVICE_CHANGE_CONFIG:SERVICE_QUERY_STATUS|SERVICE_START|SERVICE_STOP|SERVICE_ENUMERATE_DEPENDENTS));
  if (!h.h) return say(GetLastError());
  if (set) return ChangeServiceConfigW(h.h,SERVICE_NO_CHANGE,what=="auto"?SERVICE_AUTO_START:what=="manual"?SERVICE_DEMAND_START:SERVICE_DISABLED,SERVICE_NO_CHANGE,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr)?"":say(GetLastError());
  if (what=="stop"||what=="restart") {const std::string s=stop(h.h); if (!s.empty()||what=="stop") return s;}
  return start(h.h);
}
