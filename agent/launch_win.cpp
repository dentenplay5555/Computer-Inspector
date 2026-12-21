// installed programs on windows: the start menu's own list (shell:AppsFolder), which has
// store apps too
#include "launch.hpp"
#include "common/apps.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <algorithm>
#include <chrono>
#include <future>
#include <memory>
#include <thread>

// with administrator rights
bool elevated() {
  HANDLE t=nullptr; TOKEN_ELEVATION e{}; DWORD n=0;
  if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&t)) return true;
  const bool ok=GetTokenInformation(t,TokenElevation,&e,sizeof e,&n);
  CloseHandle(t);
  return !ok||e.TokenIsElevated;
}
namespace {
const GUID ENUM_ITEMS={0x94f60519,0x2850,0x4924,{0xaa,0x5a,0xd1,0x5e,0x84,0x86,0x80,0x39}};   // BHID_EnumItems
std::string utf8(const wchar_t*w) {
  int n=WideCharToMultiByte(CP_UTF8,0,w,-1,nullptr,0,nullptr,nullptr);
  std::string s(n>1?n-1:0,'\0');
  if (n>1) WideCharToMultiByte(CP_UTF8,0,w,-1,&s[0],n,nullptr,nullptr);
  return s;
}
std::wstring wide(const std::string&s) {
  int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0');
  if (n>0) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
struct com {bool ok=SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE)); ~com() {if (ok) CoUninitialize();}};
std::string text(IShellItem*i,SIGDN k) {
  wchar_t*w=nullptr;
  if (FAILED(i->GetDisplayName(k,&w))||!w) return "";
  std::string s=utf8(w);
  CoTaskMemFree(w);
  return s;
}
std::vector<inst_app> list() {               // on a thread with com
  std::vector<inst_app> v;
  IShellItem*dir=nullptr; IEnumShellItems*e=nullptr;
  if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:AppsFolder",nullptr,IID_PPV_ARGS(&dir)))) {
    if (SUCCEEDED(dir->BindToHandler(nullptr,ENUM_ITEMS,IID_PPV_ARGS(&e)))) {
      IShellItem*i=nullptr;
      while (v.size()<2000&&e->Next(1,&i,nullptr)==S_OK) {
        inst_app a{text(i,SIGDN_NORMALDISPLAY),text(i,SIGDN_PARENTRELATIVEPARSING)};
        i->Release();
        // web pages and help files are in there too
        const size_t dot=a.key.rfind('.');
        const std::string ext=apps::norm(dot==std::string::npos?"":a.key.substr(dot+1));
        static const std::set<std::string> PAGES={"chm","hlp","htm","html","url","txt","pdf","rtf"};
        if (!a.name.empty()&&!a.key.empty()&&a.key.rfind("http",0)!=0&&!PAGES.count(ext)) v.push_back(std::move(a));
      }
      e->Release();
    }
    dir->Release();
  }
  return v;
}
struct closing {std::set<DWORD> pids; int asked=0; bool denied=false;};
BOOL CALLBACK inner(HWND w,LPARAM a) {        // the app inside a store app's frame
  DWORD p=0; GetWindowThreadProcessId(w,&p);
  auto&x=*reinterpret_cast<std::pair<closing*,bool>*>(a);
  if (x.first->pids.count(p)) x.second=true;
  return !x.second;
}
BOOL CALLBACK close_win(HWND w,LPARAM a) {
  auto&c=*reinterpret_cast<closing*>(a);
  if (!IsWindowVisible(w)||GetWindow(w,GW_OWNER)) return TRUE;
  DWORD p=0; GetWindowThreadProcessId(w,&p);
  std::pair<closing*,bool> in{&c,c.pids.count(p)>0};
  if (!in.second) {
    wchar_t k[64]=L"";
    GetClassNameW(w,k,64);
    if (wcscmp(k,L"ApplicationFrameWindow")==0) EnumChildWindows(w,inner,(LPARAM)&in);
  }
  if (!in.second) return TRUE;
  if (PostMessageW(w,WM_CLOSE,0,0)) c.asked++;
  else if (GetLastError()==ERROR_ACCESS_DENIED) c.denied=true;
  return TRUE;
}
}

std::vector<inst_app> installed_apps() {
  std::vector<inst_app> v;
  std::thread([&v]{com c; v=list();}).join();
  return v;
}

std::string launch_app(const std::string&key,std::string&name,bool&waits) {
  // the student would get a program with an administrator's rights
  if (elevated()) return "the agent runs as administrator, so the program would too";
  const auto v=installed_apps();
  auto i=std::find_if(v.begin(),v.end(),[&](const inst_app&a){return a.key==key;});
  if (i==v.end()) return "not installed any more";
  name=i->name;
  auto done=std::make_shared<std::promise<std::string>>();
  auto f=done->get_future();
  // a program that needs an administrator keeps this waiting until the prompt is answered
  std::thread([key,done]{
    com c;
    std::string why;
    const std::wstring what=L"shell:AppsFolder\\"+wide(key);
    SHELLEXECUTEINFOW x{}; x.cbSize=sizeof x;
    x.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI; x.lpFile=what.c_str(); x.nShow=SW_SHOWNORMAL;
    if (!ShellExecuteExW(&x)) {
      const DWORD e=GetLastError();
      why=e==ERROR_CANCELLED?"the administrator prompt was refused":"Windows error "+std::to_string(e);
    }
    done->set_value(why);
  }).detach();
  waits=f.wait_for(std::chrono::milliseconds(2500))!=std::future_status::ready;
  return waits?"":f.get();
}

bool open_url(const std::string&url) {
  if (elevated()) return false;              // the browser would run as administrator
  std::thread([url]{
    com c;
    const std::wstring w=wide(url);
    SHELLEXECUTEINFOW x{}; x.cbSize=sizeof x;
    x.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI; x.lpFile=w.c_str(); x.nShow=SW_SHOWNORMAL;
    ShellExecuteExW(&x);
  }).detach();
  return true;
}
std::string ask_close(const std::vector<proc>&v) {
  closing c;
  for (auto&p:v) c.pids.insert((DWORD)p.pid);
  EnumWindows(close_win,(LPARAM)&c);
  return !c.asked&&c.denied?"it belongs to another user or runs as administrator":"";   // no window: still open, then it can be forced
}
