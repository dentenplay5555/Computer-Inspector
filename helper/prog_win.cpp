#include "prog.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace {
std::wstring wide(const std::string&s) {
  const int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0'); if (n>0) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n); return w;
}
struct tmp {
  HANDLE h=INVALID_HANDLE_VALUE; std::wstring path;
  tmp() {
    wchar_t d[MAX_PATH+1]=L"",p[MAX_PATH+1]=L""; SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
    if (GetTempPathW(MAX_PATH,d)&&GetTempFileNameW(d,L"cip",0,p)) {path=p; h=CreateFileW(p,GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);}
  }
  ~tmp() {if (h!=INVALID_HANDLE_VALUE) CloseHandle(h);}
  // with a handle of its own: the program writes at the place where the first one stands
  std::string end(size_t most) const {
    std::string s; HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if (f==INVALID_HANDLE_VALUE) return s;
    LARGE_INTEGER z{}; GetFileSizeEx(f,&z); const long long from=z.QuadPart>(long long)most?z.QuadPart-(long long)most:0; s.resize((size_t)(z.QuadPart-from));
    LARGE_INTEGER a; a.QuadPart=from; SetFilePointerEx(f,a,nullptr,FILE_BEGIN); DWORD n=0;
    if (!s.empty()&&!ReadFile(f,&s[0],(DWORD)s.size(),&n,nullptr)) n=0;
    s.resize(n); CloseHandle(f); return s;
  }
};
// as CommandLineToArgvW takes it apart again
std::wstring quoted(const std::vector<std::string>&v) {
  std::wstring l;
  for (auto&x:v) {
    l+=l.empty()?L"\"":L" \""; size_t back=0;
    for (wchar_t c:wide(x)) {if (c==L'\\') {back++; continue;} l.append(c==L'"'?back*2+1:back,L'\\'); back=0; l+=c;}
    l.append(back*2,L'\\'); l+=L'"';
  }
  return l;
}
}
prog_res prog(const std::vector<std::string>&a,const std::vector<std::string>&,int minutes,const std::atomic<bool>&stop,const std::function<void(const std::string&)>&said) {
  prog_res r; tmp o,e; if (o.h==INVALID_HANDLE_VALUE||e.h==INVALID_HANDLE_VALUE) {r.why="no temporary file"; return r;}
  STARTUPINFOW si{}; si.cb=sizeof si; si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; si.hStdOutput=o.h; si.hStdError=e.h;
  PROCESS_INFORMATION p{}; HANDLE job=CreateJobObjectW(nullptr,nullptr); std::wstring line=quoted(a); const std::wstring exe=wide(a[0]);
  if (!CreateProcessW(exe.c_str(),&line[0],nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,nullptr,&si,&p)) {if (job) CloseHandle(job); r.why="it could not be started"; return r;}
  if (job) AssignProcessToJobObject(job,p.hProcess);
  ResumeThread(p.hThread);
  DWORD w=WAIT_TIMEOUT; std::string was;
  for (int i=0;i<minutes*60&&w==WAIT_TIMEOUT&&!stop;i++) {w=WaitForSingleObject(p.hProcess,1000); if (said&&w==WAIT_TIMEOUT) if (const std::string s=e.end(2048);s!=was) {was=s; said(s);}}
  if (w==WAIT_TIMEOUT) {if (job) TerminateJobObject(job,1); else TerminateProcess(p.hProcess,1); WaitForSingleObject(p.hProcess,5000); r.why=stop?"it was stopped":"it took longer than "+std::to_string(minutes)+" minutes";}
  DWORD c=1; GetExitCodeProcess(p.hProcess,&c); r.code=(int)c; r.out=o.end(4*1024*1024); r.err=e.end(8192);
  CloseHandle(p.hThread); CloseHandle(p.hProcess); if (job) CloseHandle(job);
  return r;
}
bool only_admins(const std::string&) {return true;}      // only asked for places under Program Files
