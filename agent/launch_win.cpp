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

mark_done run_line(const std::string&line) {
  mark_done d;
  if (elevated()) {d.why="the agent runs as administrator, so the program would too"; return d;}
  wchar_t dir[MAX_PATH+1]=L"",path[MAX_PATH+1]=L"";
  SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
  if (!GetTempPathW(MAX_PATH,dir)||!GetTempFileNameW(dir,L"cir",0,path)) {d.why="no temporary file"; return d;}
  // gone with the last program that has it open
  HANDLE f=CreateFileW(path,GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
  HANDLE no=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
  if (f==INVALID_HANDLE_VALUE) {d.why="no temporary file"; if (no!=INVALID_HANDLE_VALUE) CloseHandle(no); return d;}
  wchar_t sys[MAX_PATH+1]=L""; GetSystemDirectoryW(sys,MAX_PATH);
  const std::wstring exe=std::wstring(sys)+L"\\cmd.exe"; std::wstring c=L"\""+exe+L"\" /d /v:on /s /c \"chcp 65001>nul&\""+exe+L"\" /d /v:off /s /c \"!CI_LINE!\"\"";
  // utf-8 output, thai too: only a cmd that starts after chcp uses it. "!" puts the line in as it is
  // only these two handles go to it
  SIZE_T z=0; InitializeProcThreadAttributeList(nullptr,1,0,&z); std::vector<char> mem(z);
  STARTUPINFOEXW si{}; si.StartupInfo.cb=sizeof si; si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)mem.data();
  HANDLE give[2]={f,no};
  InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&z);
  UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,give,sizeof give,nullptr,nullptr);
  si.StartupInfo.dwFlags=STARTF_USESTDHANDLES; si.StartupInfo.hStdInput=no; si.StartupInfo.hStdOutput=si.StartupInfo.hStdError=f;
  PROCESS_INFORMATION p{};
  const char*home=std::getenv("USERPROFILE"); const std::wstring at=home?wide(home):L"";
  SetEnvironmentVariableW(L"CI_LINE",wide(line).c_str());
  const BOOL ok=CreateProcessW(exe.c_str(),&c[0],nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,at.empty()?nullptr:at.c_str(),&si.StartupInfo,&p);
  const DWORD e=GetLastError();
  SetEnvironmentVariableW(L"CI_LINE",nullptr);
  DeleteProcThreadAttributeList(si.lpAttributeList); CloseHandle(no);
  if (!ok) {CloseHandle(f); d.why="Windows error "+std::to_string(e); return d;}
  d.waits=WaitForSingleObject(p.hProcess,2500)!=WAIT_OBJECT_0;
  DWORD code=0; if (!d.waits&&GetExitCodeProcess(p.hProcess,&code)) d.code=(int)code;
  CloseHandle(p.hThread); CloseHandle(p.hProcess);
  // read through a handle of its own: the program goes on writing at the place of the other one
  HANDLE r=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
  char b[2000]; DWORD n=0; LARGE_INTEGER s{};
  if (r!=INVALID_HANDLE_VALUE) {
    GetFileSizeEx(r,&s); s.QuadPart-=s.QuadPart>(LONGLONG)sizeof b?(LONGLONG)sizeof b:s.QuadPart;
    SetFilePointerEx(r,s,nullptr,FILE_BEGIN);
    if (ReadFile(r,b,sizeof b,&n,nullptr)&&n) {
      int from=0; while (s.QuadPart&&from<3&&from<(int)n&&(b[from]&0xC0)==0x80) from++;      // cut in a letter
      UINT cp=CP_UTF8; int k=MultiByteToWideChar(cp,MB_ERR_INVALID_CHARS,b+from,(int)n-from,nullptr,0);
      if (k<=0) {cp=GetOEMCP(); k=MultiByteToWideChar(cp,0,b+from,(int)n-from,nullptr,0);}      // a program that does not know utf-8
      if (k>0) {std::wstring w(k,L'\0'); MultiByteToWideChar(cp,0,b+from,(int)n-from,&w[0],k); d.say=utf8(w.c_str());}
    }
    CloseHandle(r);
  }
  CloseHandle(f);
  return d;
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
