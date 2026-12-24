// website guard (README "Blocked websites"): a windows service that asks the server which
// websites are blocked on this pc and writes them into the policies of edge, chrome and
// firefox. they then stay closed even when a browser is started in a way that goes around the
// dns filter. it runs as the system, so a student can neither end it nor change the policies.
// when the server has a certificate for its "blocked" page, this pc is made to trust that one, and
// no older one, and firefox gets no list: it would only read it when it starts.
//   guard --host 192.168.1.20 --pin 3fa2-...            as a service (setup/web-filter.ps1)
//   guard --once --host 192.168.1.20 --pin 3fa2-...     asks and writes once, says what it did
//   guard --clear                                       takes its entries out again
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <set>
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
struct wish {std::vector<std::string> sites,only; bool focus=false; std::string ca; std::vector<std::string> cut;};   // ca: pem. cut: addresses to end connections to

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
  if (p.firefox&&!w.ca.empty()) return v;    // it shows the server's page instead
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

// ---------- the certificate for the "blocked" page ----------
static const wchar_t CA_NAME[]=L"Computer Inspector blocked page";     // what the server calls it (server/webca.cpp)
static const wchar_t OURS[]=L"SOFTWARE\\Computer Inspector";           // Cert: its fingerprint, CertTime: since when, Roots: the policy is ours
static const wchar_t FF_CERTS[]=L"SOFTWARE\\Policies\\Mozilla\\Firefox\\Certificates";
static std::string print_of(PCCERT_CONTEXT c) {return fp_sha256(c->pbCertEncoded,c->cbCertEncoded);}
static bool named_ours(PCCERT_CONTEXT c) {
  wchar_t n[300]=L"";
  CertGetNameStringW(c,CERT_NAME_SIMPLE_DISPLAY_TYPE,0,nullptr,n,300);
  return std::wstring(n).rfind(CA_NAME,0)==0;
}
static PCCERT_CONTEXT cert_of(const std::string&pem) {
  std::vector<BYTE> b(pem.size()+1); DWORD n=(DWORD)b.size();
  if (pem.empty()||!CryptStringToBinaryA(pem.c_str(),0,CRYPT_STRING_BASE64HEADER,b.data(),&n,nullptr,nullptr)) return nullptr;
  return CertCreateCertificateContext(X509_ASN_ENCODING,b.data(),n);
}
static HCERTSTORE roots(bool change) {
  return CertOpenStore(CERT_STORE_PROV_SYSTEM_W,0,0,CERT_SYSTEM_STORE_LOCAL_MACHINE|(change?0:CERT_STORE_READONLY_FLAG),L"ROOT");
}
// "" or the fingerprint of the one this pc trusts
static std::string trusted() {
  std::string fp;
  if (HCERTSTORE s=roots(false)) {
    for (PCCERT_CONTEXT c=nullptr;(c=CertEnumCertificatesInStore(s,c));) if (named_ours(c)) fp=print_of(c);
    CertCloseStore(s,0);
  }
  return fp;
}
static bool ours(const wchar_t*name,DWORD type,void*b,DWORD n) {return RegGetValueW(HKEY_LOCAL_MACHINE,OURS,name,type|RRF_SUBKEY_WOW6464KEY,nullptr,b,&n)==ERROR_SUCCESS;}
static ULONGLONG file_time() {FILETIME f; GetSystemTimeAsFileTime(&f); return (ULONGLONG)f.dwHighDateTime<<32|f.dwLowDateTime;}
// firefox takes this pc's certificates only when told to, and when it starts
static void firefox_roots(bool on) {
  DWORD v=0,n=sizeof v,mine=0;
  const bool has=RegGetValueW(HKEY_LOCAL_MACHINE,FF_CERTS,L"ImportEnterpriseRoots",RRF_RT_REG_DWORD|RRF_SUBKEY_WOW6464KEY,nullptr,&v,&n)==ERROR_SUCCESS;
  ours(L"Roots",RRF_RT_REG_DWORD,&mine,sizeof mine);
  HKEY k;
  if (on) {
    if (has) return;                         // the school's own choice stays
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,FF_CERTS,0,nullptr,0,KEY_WRITE|KEY_WOW64_64KEY,nullptr,&k,nullptr)!=ERROR_SUCCESS) return;
    v=1; RegSetValueExW(k,L"ImportEnterpriseRoots",0,REG_DWORD,(const BYTE*)&v,sizeof v); RegCloseKey(k);
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,OURS,0,nullptr,0,KEY_WRITE|KEY_WOW64_64KEY,nullptr,&k,nullptr)==ERROR_SUCCESS) {
      RegSetValueExW(k,L"Roots",0,REG_DWORD,(const BYTE*)&v,sizeof v); RegCloseKey(k);
    }
    return;
  }
  if (!mine) return;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,FF_CERTS,0,KEY_WRITE|KEY_WOW64_64KEY,&k)==ERROR_SUCCESS) {RegDeleteValueW(k,L"ImportEnterpriseRoots"); RegCloseKey(k);}
  // only what is empty now
  for (const wchar_t*key:{FF_CERTS,L"SOFTWARE\\Policies\\Mozilla\\Firefox",L"SOFTWARE\\Policies\\Mozilla"}) {
    DWORD subs=1,vals=1;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,key,0,KEY_READ|KEY_WOW64_64KEY,&k)!=ERROR_SUCCESS) break;
    RegQueryInfoKeyW(k,nullptr,nullptr,nullptr,&subs,nullptr,nullptr,&vals,nullptr,nullptr,nullptr,nullptr);
    RegCloseKey(k);
    if (subs||vals||RegDeleteKeyExW(HKEY_LOCAL_MACHINE,key,KEY_WOW64_64KEY,0)!=ERROR_SUCCESS) break;
  }
  RegDeleteKeyValueW(HKEY_LOCAL_MACHINE,OURS,L"Roots");
}
// makes this pc trust exactly that one of ours. "": none
static bool trust(const std::string&pem) {
  PCCERT_CONTEXT want=cert_of(pem);
  if (want&&!named_ours(want)) {CertFreeCertificateContext(want); want=nullptr;}    // nothing else is ever let in
  if (!pem.empty()&&!want) return false;
  const std::string fp=want?print_of(want):"";
  bool ok=true,there=false,other=false;
  if (HCERTSTORE s=roots(false)) {
    for (PCCERT_CONTEXT c=nullptr;(c=CertEnumCertificatesInStore(s,c));) if (named_ours(c)) (print_of(c)==fp?there:other)=true;
    CertCloseStore(s,0);
  }
  if (other||(want&&!there)) {
    HCERTSTORE s=roots(true);
    if (!s) ok=false;
    else {
      if (want&&!there&&!CertAddCertificateContextToStore(s,want,CERT_STORE_ADD_REPLACE_EXISTING,nullptr)) ok=false;
      std::vector<PCCERT_CONTEXT> old;
      for (PCCERT_CONTEXT c=nullptr;(c=CertEnumCertificatesInStore(s,c));) if (named_ours(c)&&print_of(c)!=fp) old.push_back(CertDuplicateCertificateContext(c));
      for (auto c:old) if (!CertDeleteCertificateFromStore(c)) ok=false;
      CertCloseStore(s,0);
    }
  }
  firefox_roots(want!=nullptr);
  if (want&&ok) {
    char was[80]="";
    DWORD n=sizeof was;
    if (RegGetValueA(HKEY_LOCAL_MACHINE,"SOFTWARE\\Computer Inspector","Cert",RRF_RT_REG_SZ|RRF_SUBKEY_WOW6464KEY,nullptr,was,&n)!=ERROR_SUCCESS||fp!=was) {
      const ULONGLONG now=file_time(); HKEY k;
      if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,OURS,0,nullptr,0,KEY_WRITE|KEY_WOW64_64KEY,nullptr,&k,nullptr)==ERROR_SUCCESS) {
        RegSetValueExA(k,"Cert",0,REG_SZ,(const BYTE*)fp.c_str(),(DWORD)fp.size()+1);
        RegSetValueExW(k,L"CertTime",0,REG_QWORD,(const BYTE*)&now,sizeof now); RegCloseKey(k);
      }
    }
  }
  if (want) CertFreeCertificateContext(want);
  return ok;
}
// is a firefox open that started before this pc got the certificate
static bool old_firefox() {
  ULONGLONG since=0;
  if (!ours(L"CertTime",RRF_RT_REG_QWORD,&since,sizeof since)) return false;
  HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
  if (s==INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W e{}; e.dwSize=sizeof e; bool old=false;
  for (BOOL on=Process32FirstW(s,&e);on&&!old;on=Process32NextW(s,&e)) {
    if (_wcsicmp(e.szExeFile,L"firefox.exe")) continue;
    if (HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,e.th32ProcessID)) {
      FILETIME a,b,c,d;
      if (GetProcessTimes(p,&a,&b,&c,&d)) old=((ULONGLONG)a.dwHighDateTime<<32|a.dwLowDateTime)<since;
      CloseHandle(p);
    }
  }
  CloseHandle(s);
  return old;
}
// ends the open connections to these addresses (ipv4), so that a page that was open does not go on
static int cut(const std::vector<std::string>&at) {
  std::set<DWORD> to; int n=0;
  for (auto&a:at) {in_addr x; if (inet_pton(AF_INET,a.c_str(),&x)==1) to.insert(x.s_addr);}
  if (to.empty()) return 0;
  std::vector<char> b(1<<16); DWORD len=(DWORD)b.size(); DWORD r;
  while ((r=GetTcpTable((MIB_TCPTABLE*)b.data(),&len,FALSE))==ERROR_INSUFFICIENT_BUFFER) b.resize(len+=4096);
  if (r!=NO_ERROR) return 0;
  auto*t=(MIB_TCPTABLE*)b.data();
  for (DWORD i=0;i<t->dwNumEntries;i++) {
    MIB_TCPROW row=t->table[i];
    if (!to.count(row.dwRemoteAddr)||row.dwState!=MIB_TCP_STATE_ESTAB) continue;
    row.dwState=MIB_TCP_STATE_DELETE_TCB;
    if (SetTcpEntry(&row)==NO_ERROR) n++;
  }
  return n;
}
static void forget_names() {
  if (HMODULE d=LoadLibraryExW(L"dnsapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)) {
    if (auto f=(BOOL(WINAPI*)())(void*)GetProcAddress(d,"DnsFlushResolverCache")) f();
    FreeLibrary(d);
  }
}

static bool ask(wish&w,std::string&info) {
  std::string body;
  if (pinned_get(host,port,pin,"/weblist?ca="+trusted()+(old_firefox()?"&ff":""),body,info)!=pin_result::ok&&
      pinned_get(host,port,pin,"/weblist",body,info)!=pin_result::ok) return false;      // an older server
  const json j=json::parse(body,nullptr,false);
  if (!j.is_object()||!j.contains("sites")||!j["sites"].is_array()) {info="not a list"; return false;}
  w={};
  if (j.contains("ca")&&j["ca"].is_string()) w.ca=j["ca"].get<std::string>();
  if (j.contains("cut")&&j["cut"].is_array()) for (auto&a:j["cut"]) if (a.is_string()) w.cut.push_back(a.get<std::string>());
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
  ULONGLONG good=GetTickCount64(),changed=0; wish last; bool first=true;
  do {
    wish v; std::string info;
    if (ask(v,info)) {
      good=GetTickCount64();
      if (!trust(v.ca)) v.ca.clear();        // then firefox gets the list after all
      put(v);
      if (!first&&(v.sites!=last.sites||v.only!=last.only||v.focus!=last.focus)) {changed=good; forget_names();}
      // browsers know the old address for up to a minute more, and connect to it again
      if (changed&&good-changed<120000) cut(v.cut);
      last=v; first=false;
    } else if (GetTickCount64()-good>KEEP_MS) {last.sites.clear(); last.only.clear(); last.focus=false; put(last);}
  } while (WaitForSingleObject(stop_ev,EVERY_MS)==WAIT_TIMEOUT);
  put({}); trust("");                        // only an administrator can stop it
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
    const bool a=put({}),b=trust("");
    if (a&&b) return 0;
    std::cerr<<"Not allowed. Run this as administrator.\n";
    return 1;
  }
  if (host.empty()||pin.empty()) {std::cerr<<"Usage: guard --once --host <server> --pin <pin>, or guard --clear\nsetup\\web-filter.ps1 installs it as a service.\n"; return 2;}
  if (!tls_global_init()) return 1;
  if (once) {
    wish v; std::string info;
    if (!ask(v,info)) {std::cerr<<"Error: "<<info<<'\n'; return 1;}
    if (!trust(v.ca)||!put(v)) {std::cerr<<"The policies cannot be written. Run this as administrator.\n"; return 1;}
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
