// website guard (README "Blocked websites"): a windows service that asks the server which
// websites are blocked on this pc and writes them into the policies of edge, chrome and
// firefox. they then stay closed even when a browser is started in a way that goes around the
// dns filter. it runs as the system, so a student can neither end it nor change the policies.
//   guard --host 192.168.1.20 --pin 3fa2-...            as a service (setup/web-filter.ps1)
//   guard --once --host 192.168.1.20 --pin 3fa2-...     asks and writes once, says what it did
//   guard --clear                                       takes its entries out again
#include <winsock2.h>
#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include "agent/json.hpp"
#include "agent/pin.hpp"
#include "common/sites.hpp"
#include "common/tlspin.hpp"
using json=nlohmann::json;

static wchar_t NAME[]=L"ComputerInspectorGuard";
static const DWORD EVERY_MS=10000;
static const ULONGLONG KEEP_MS=300000;       // without the server for this long: nothing is blocked
// entries of these lists are numbered. ours start here, so those of the school stay
static const int FIRST=9001,LAST=9999;
// firefox only takes a list whose first entry is named 1. without one of the school's, this
// blocks nothing (.invalid never exists) and is known as ours by its text
static const wchar_t MARK[]=L"*://computer-inspector.invalid/*";
struct place {const wchar_t*key; bool firefox,open;};   // open: exceptions, for focus mode
static const place PLACES[]={
  {L"SOFTWARE\\Policies\\Microsoft\\Edge\\URLBlocklist",false,false},
  {L"SOFTWARE\\Policies\\Google\\Chrome\\URLBlocklist",false,false},
  {L"SOFTWARE\\Policies\\Mozilla\\Firefox\\WebsiteFilter\\Block",true,false},
  {L"SOFTWARE\\Policies\\Microsoft\\Edge\\URLAllowlist",false,true},
  {L"SOFTWARE\\Policies\\Google\\Chrome\\URLAllowlist",false,true},
  {L"SOFTWARE\\Policies\\Mozilla\\Firefox\\WebsiteFilter\\Exceptions",true,true}};
// focus: nothing but "only" opens, and the student's page of the agent
struct wish {std::vector<std::string> sites,only; bool focus=false;};

static std::string host,pin;
static int port=8081;
static HANDLE stop_ev;
static SERVICE_STATUS_HANDLE sh;
static SERVICE_STATUS st{};

static std::wstring wide(const std::string&s) {return std::wstring(s.begin(),s.end());}   // ascii only
static std::wstring read_text(HKEY k,const std::wstring&name) {
  wchar_t b[600]; DWORD n=sizeof b;
  return RegGetValueW(k,nullptr,name.c_str(),RRF_RT_REG_SZ,nullptr,b,&n)==ERROR_SUCCESS?std::wstring(b):std::wstring();
}
static std::vector<std::wstring> texts(const place&p,const wish&w) {
  std::vector<std::wstring> v;
  auto add=[&](const std::string&s){v.push_back(p.firefox?L"*://*."+wide(s)+L"/*":wide(s));};
  if (p.open) {
    if (!w.focus) return v;
    for (const wchar_t*h:{L"127.0.0.1",L"localhost"}) v.push_back(p.firefox?L"*://"+std::wstring(h)+L"/*":h);
    for (auto&s:w.only) add(s);
    return v;
  }
  if (w.focus) {if (p.firefox) v.push_back(L"*://*/*"); else {v.push_back(L"http://*"); v.push_back(L"https://*");}}
  for (auto&s:w.sites) add(s);
  return v;
}
// makes our entries exactly these, and touches nothing that is right already (browsers notice
// every change). false when the registry refuses
static bool put(const wish&w) {
  bool ok=true;
  for (const place&p:PLACES) {
    const std::vector<std::wstring> v=texts(p,w);
    HKEY k;
    LSTATUS r=v.empty()?RegOpenKeyExW(HKEY_LOCAL_MACHINE,p.key,0,KEY_READ|KEY_WRITE|KEY_WOW64_64KEY,&k)
                       :RegCreateKeyExW(HKEY_LOCAL_MACHINE,p.key,0,nullptr,0,KEY_READ|KEY_WRITE|KEY_WOW64_64KEY,nullptr,&k,nullptr);
    if (r==ERROR_FILE_NOT_FOUND&&v.empty()) continue;
    if (r!=ERROR_SUCCESS) {ok=false; continue;}
    std::vector<std::wstring> old;
    for (DWORD i=0;;i++) {
      wchar_t n[300]; DWORD len=300;
      if (RegEnumValueW(k,i,n,&len,nullptr,nullptr,nullptr,nullptr)!=ERROR_SUCCESS) break;
      const int num=_wtoi(n);
      if (num>=FIRST&&num<=LAST&&std::to_wstring(num)==n) old.push_back(n);
    }
    std::vector<std::wstring> keep;
    if (p.firefox) {
      const std::wstring one=read_text(k,L"1");
      if (one.empty()&&!v.empty()) {
        // it must also come first: the rest is written again after it
        for (auto&n:old) RegDeleteValueW(k,n.c_str());
        old.clear();
        if (RegSetValueExW(k,L"1",0,REG_SZ,(const BYTE*)MARK,sizeof MARK)!=ERROR_SUCCESS) ok=false;
      } else if (one==MARK&&v.empty()&&RegDeleteValueW(k,L"1")!=ERROR_SUCCESS) ok=false;
    }
    for (size_t i=0;i<v.size()&&FIRST+(int)i<=LAST;i++) {
      const std::wstring n=std::to_wstring(FIRST+(int)i),&t=v[i];
      keep.push_back(n);
      if (read_text(k,n)!=t&&RegSetValueExW(k,n.c_str(),0,REG_SZ,(const BYTE*)t.c_str(),(DWORD)((t.size()+1)*sizeof(wchar_t)))!=ERROR_SUCCESS) ok=false;
    }
    for (auto&n:old) if (std::find(keep.begin(),keep.end(),n)==keep.end()&&RegDeleteValueW(k,n.c_str())!=ERROR_SUCCESS) ok=false;
    DWORD subs=0,vals=0;
    RegQueryInfoKeyW(k,nullptr,nullptr,nullptr,&subs,nullptr,nullptr,&vals,nullptr,nullptr,nullptr,nullptr);
    RegCloseKey(k);
    // an empty list is not left behind, nor are the keys above it: WebsiteFilter, then Firefox
    std::wstring key=p.key;
    for (int up=0;v.empty()&&!subs&&!vals&&up<3&&std::count(key.begin(),key.end(),L'\\')>2;up++) {
      if (RegDeleteKeyExW(HKEY_LOCAL_MACHINE,key.c_str(),KEY_WOW64_64KEY,0)!=ERROR_SUCCESS) break;
      key=key.substr(0,key.rfind(L'\\'));
      HKEY q; subs=vals=1;
      if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,key.c_str(),0,KEY_READ|KEY_WOW64_64KEY,&q)!=ERROR_SUCCESS) break;
      RegQueryInfoKeyW(q,nullptr,nullptr,nullptr,&subs,nullptr,nullptr,&vals,nullptr,nullptr,nullptr,nullptr);
      RegCloseKey(q);
    }
  }
  return ok;
}
static bool ask(wish&w,std::string&info) {
  std::string body;
  if (pinned_get(host,port,pin,"/weblist",body,info)!=pin_result::ok) return false;
  const json j=json::parse(body,nullptr,false);
  if (!j.is_object()||!j.contains("sites")||!j["sites"].is_array()) {info="not a list"; return false;}
  w={};
  w.focus=j.contains("only")&&j["only"].is_array();
  for (auto&[k,v]:{std::pair<const char*,std::vector<std::string>*>{"sites",&w.sites},{"only",&w.only}})
    if (j.contains(k)&&j[k].is_array()) for (auto&s:j[k]) if (s.is_string()) {
      const std::string n=sites::norm(s.get<std::string>());
      if (sites::bad_rule(n).empty()) v->push_back(n);
    }
  return true;
}

static void say(DWORD state) {
  st.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
  st.dwCurrentState=state;
  st.dwControlsAccepted=state==SERVICE_RUNNING?SERVICE_ACCEPT_STOP:0;
  st.dwWaitHint=state==SERVICE_STOP_PENDING?30000:0;
  SetServiceStatus(sh,&st);
}
static DWORD WINAPI on_control(DWORD c,DWORD,void*,void*) {
  if (c==SERVICE_CONTROL_STOP) {say(SERVICE_STOP_PENDING); SetEvent(stop_ev);}
  return c==SERVICE_CONTROL_STOP||c==SERVICE_CONTROL_INTERROGATE?NO_ERROR:ERROR_CALL_NOT_IMPLEMENTED;
}
static void WINAPI service(DWORD,wchar_t**) {
  sh=RegisterServiceCtrlHandlerExW(NAME,on_control,nullptr);
  if (!sh) return;
  say(SERVICE_RUNNING);
  // what was blocked when the pc went off stays until the server answers or does not for a while
  ULONGLONG good=GetTickCount64();
  do {
    wish v; std::string info;
    if (ask(v,info)) {good=GetTickCount64(); put(v);}
    else if (GetTickCount64()-good>KEEP_MS) put({});
  } while (WaitForSingleObject(stop_ev,EVERY_MS)==WAIT_TIMEOUT);
  put({});                                   // only an administrator can stop it
  say(SERVICE_STOPPED);
}

int main(int argc,char**argv) {
  bool once=false,clear=false;
  for (int i=1;i<argc;i++) {
    const std::string a=argv[i];
    if (a=="--host"&&i+1<argc) host=argv[++i];
    else if (a=="--pin"&&i+1<argc) pin=argv[++i];
    else if (a=="--port"&&i+1<argc) port=std::atoi(argv[++i]);
    else if (a=="--once") once=true;
    else if (a=="--clear") clear=true;
  }
  if (clear) {
    if (put({})) return 0;
    std::cerr<<"Not allowed. Run this as administrator.\n";
    return 1;
  }
  if (host.empty()||pin.empty()) {std::cerr<<"Usage: guard --once --host <server> --pin <pin>, or guard --clear\nsetup\\web-filter.ps1 installs it as a service.\n"; return 2;}
  if (!tls_global_init()) return 1;
  if (once) {
    wish v; std::string info;
    if (!ask(v,info)) {std::cerr<<"Error: "<<info<<'\n'; return 1;}
    if (!put(v)) {std::cerr<<"The policies cannot be written. Run this as administrator.\n"; return 1;}
    std::cout<<v.sites.size()<<" blocked";
    for (auto&s:v.sites) std::cout<<' '<<s;
    if (v.focus) {std::cout<<", only"; for (auto&s:v.only) std::cout<<' '<<s;}
    std::cout<<'\n';
    return 0;
  }
  stop_ev=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  SERVICE_TABLE_ENTRYW t[]={{NAME,service},{nullptr,nullptr}};
  if (!StartServiceCtrlDispatcherW(t)) {std::cerr<<"This runs as a service: see setup\\web-filter.ps1, or use --once\n"; return 1;}
  return 0;
}
