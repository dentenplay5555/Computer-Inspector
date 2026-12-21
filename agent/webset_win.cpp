#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "webset.hpp"
#include "launch.hpp"
#include "common/exedir.hpp"
#include "web_filter_ps1.hpp"
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <vector>
using json=nlohmann::json;

namespace {
const wchar_t RULES[]=L"SYSTEM\\CurrentControlSet\\Services\\Dnscache\\Parameters\\DnsPolicyConfig";
const wchar_t TAG[]=L"Computer Inspector website filter";   // $tag in the script
const wchar_t SERVICE[]=L"ComputerInspectorGuard";
const ULONGLONG MOST_MS=180000;
std::wstring wide(const std::string&s) {
  const int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w((size_t)n,L'\0');
  MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
// "" if it has none
std::string address(const std::string&host) {
  addrinfo want{},*to=nullptr; want.ai_family=AF_INET; want.ai_socktype=SOCK_DGRAM;
  if (getaddrinfo(host.c_str(),nullptr,&want,&to)!=0||!to) return "";
  char b[64]="";
  inet_ntop(AF_INET,&reinterpret_cast<sockaddr_in*>(to->ai_addr)->sin_addr,b,sizeof b);
  freeaddrinfo(to);
  return b;
}
// is that address one of this computer's. connecting a udp socket sends nothing
bool own_address(const std::string&ip) {
  sockaddr_in to{},me{}; int n=sizeof me; to.sin_family=AF_INET; to.sin_port=htons(9);
  if (inet_pton(AF_INET,ip.c_str(),&to.sin_addr)!=1) return false;
  const SOCKET s=socket(AF_INET,SOCK_DGRAM,0); if (s==INVALID_SOCKET) return false;
  const bool yes=connect(s,(sockaddr*)&to,sizeof to)==0&&getsockname(s,(sockaddr*)&me,&n)==0&&me.sin_addr.s_addr==to.sin_addr.s_addr;
  closesocket(s);
  return yes;
}
std::wstring text(HKEY k,const std::wstring&sub,const wchar_t*name) {
  wchar_t b[600]; DWORD n=sizeof b;
  return RegGetValueW(k,sub.c_str(),name,RRF_RT_REG_SZ,nullptr,b,&n)==ERROR_SUCCESS?std::wstring(b):std::wstring();
}
// does the script's dns rule lead to this address. "": is there one at all
bool rule_to(const std::string&ip) {
  HKEY k;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,RULES,0,KEY_READ,&k)!=ERROR_SUCCESS) return false;
  bool yes=false;
  for (DWORD i=0;!yes;i++) {
    wchar_t name[256]; DWORD n=256;
    if (RegEnumKeyExW(k,i,name,&n,nullptr,nullptr,nullptr,nullptr)!=ERROR_SUCCESS) break;
    if (text(k,name,L"Comment")!=TAG) continue;
    const std::wstring to=text(k,name,L"GenericDNSServers");
    yes=ip.empty()||to.substr(0,to.find(L';'))==wide(ip);
  }
  RegCloseKey(k);
  return yes;
}
bool guard_there() {
  SC_HANDLE m=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT); if (!m) return false;
  SC_HANDLE s=OpenServiceW(m,SERVICE,SERVICE_QUERY_STATUS);
  const bool yes=s!=nullptr;
  if (s) CloseServiceHandle(s);
  CloseServiceHandle(m);
  return yes;
}
std::string bytes(const std::wstring&p) {
  std::ifstream f(std::filesystem::path(p),std::ios::binary);
  return {std::istreambuf_iterator<char>(f),{}};
}
// the installed guard is another version than the one beside the agent
bool guard_old(const std::string&beside) {
  wchar_t d[MAX_PATH]; const DWORD n=GetEnvironmentVariableW(L"ProgramFiles",d,MAX_PATH);
  if (!n||n>=MAX_PATH||beside.empty()) return false;
  const std::string is=bytes(std::wstring(d)+L"\\Computer Inspector\\guard.exe");
  return !is.empty()&&is!=bytes(wide(beside));
}
std::string guard_file() {
  const std::string p=exe_dir()+"\\guard.exe";
  return GetFileAttributesW(wide(p).c_str())==INVALID_FILE_ATTRIBUTES?"":p;
}
std::string ps_text(const std::string&s) {     // for powershell
  std::string r="'";
  for (char c:s) {r+=c; if (c=='\'') r+=c;}
  return r+"'";
}
struct handle {HANDLE h=nullptr; void close() {if (h) CloseHandle(h); h=nullptr;} ~handle() {close();}};
}

std::string web_needs_admin(const std::string&host) {
  if (elevated()) return "";
  const std::string ip=address(host);
  if (ip.rfind("127.",0)==0||(!ip.empty()&&own_address(ip))||rule_to(ip)) return "";
  return rule_to("")?"this computer is set up for a server at another address":"this computer is not set up for the website filter yet";
}
WebSet::WebSet(std::string host,std::string pin,std::string cannot,std::function<void(const json&)> said)
  :host_(std::move(host)),pin_(std::move(pin)),cannot_(std::move(cannot)),said_(std::move(said)) {}
WebSet::~WebSet() {
  end_=true;
  if (th_.joinable()) th_.join();
}
json WebSet::state() const {
  const std::string ip=address(host_),g=guard_file();
  return {{"why",!cannot_.empty()?cannot_:elevated()?"":"not admin"},{"on",!ip.empty()&&rule_to(ip)},{"guard",guard_there()&&!guard_old(g)},{"has",!g.empty()}};
}
void WebSet::run(int http_port) {
  if (busy_.exchange(true)) return;
  if (th_.joinable()) th_.join();
  th_=std::thread([this,http_port]{
    std::cout<<"Setting this computer up for the website filter"<<std::endl;
    const std::string why=work(http_port);
    if (end_) return;
    (why.empty()?std::cout:std::cerr)<<"Website filter: "<<(why.empty()?"this computer is set up":why)<<std::endl;
    json a=state();
    a["type"]="web_setup_done"; a["ok"]=why.empty(); if (!why.empty()) a["failed"]=why;
    busy_=false;
    said_(a);
  });
}
std::string WebSet::work(int http_port) {
  if (!cannot_.empty()) return cannot_;
  if (!elevated()) return "not admin";
  const std::string ip=address(host_);
  if (ip.empty()) return "the server's address was not found";
  if (ip.rfind("127.",0)==0||own_address(ip)) return "this is the server's own computer";
  std::string cmd="[Console]::OutputEncoding=New-Object Text.UTF8Encoding $false; try{ & ([scriptblock]::Create([Console]::In.ReadToEnd())) -Server "+ps_text(ip);
  if (const std::string g=guard_file();!g.empty()) cmd+=" -Pin "+ps_text(pin_)+" -Port "+std::to_string(http_port)+" -Guard "+ps_text(g);
  cmd+=" }catch{ Write-Host $_.Exception.Message; exit 1 }";
  wchar_t sys[MAX_PATH]; const UINT sn=GetSystemDirectoryW(sys,MAX_PATH);
  if (!sn||sn>=MAX_PATH) return "PowerShell could not be started";
  const std::wstring exe=std::wstring(sys)+L"\\WindowsPowerShell\\v1.0\\powershell.exe";
  std::wstring line=L"\""+exe+L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""+wide(cmd)+L"\"";
  SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
  handle in_r,in_w,out_r,out_w,pr;
  if (!CreatePipe(&in_r.h,&in_w.h,&sa,0)||!CreatePipe(&out_r.h,&out_w.h,&sa,0)) return "PowerShell could not be started";
  SetHandleInformation(in_w.h,HANDLE_FLAG_INHERIT,0); SetHandleInformation(out_r.h,HANDLE_FLAG_INHERIT,0);
  STARTUPINFOW si{}; si.cb=sizeof si; si.dwFlags=STARTF_USESTDHANDLES; si.hStdInput=in_r.h; si.hStdOutput=si.hStdError=out_w.h;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(),&line[0],nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,sys,&si,&pi)) return "PowerShell could not be started";
  CloseHandle(pi.hThread); pr.h=pi.hProcess; in_r.close(); out_w.close();
  const size_t all=sizeof WEB_FILTER_PS1-1;
  for (size_t at=0;at<all;) {DWORD n=0; if (!WriteFile(in_w.h,WEB_FILTER_PS1+at,(DWORD)(all-at),&n,nullptr)||!n) break; at+=n;}
  in_w.close();
  std::string said;
  const ULONGLONG t0=GetTickCount64();
  for (bool over=false;;) {
    DWORD n=0;
    while (PeekNamedPipe(out_r.h,nullptr,0,nullptr,&n,nullptr)&&n) {
      char b[4096]; DWORD got=0;
      if (!ReadFile(out_r.h,b,sizeof b,&got,nullptr)||!got) break;
      if (said.size()<65536) said.append(b,got);
    }
    if (over) break;
    if (end_) return "ended";                 // the script finishes by itself
    if (GetTickCount64()-t0>MOST_MS) {TerminateProcess(pr.h,1); return "it took too long";}
    over=WaitForSingleObject(pr.h,100)==WAIT_OBJECT_0;
  }
  DWORD code=1; GetExitCodeProcess(pr.h,&code);
  if (!code) return "";
  // the last line says why
  while (!said.empty()&&std::isspace((unsigned char)said.back())) said.pop_back();
  const size_t nl=said.find_last_of("\r\n");
  if (nl!=std::string::npos) said.erase(0,nl+1);
  return said.empty()?"the script ended with "+std::to_string(code):said.substr(0,300);
}
