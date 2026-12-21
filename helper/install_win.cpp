// winget for packages, msiexec and the installers themselves for files, and what a program has
// entered for its removal
#include "install.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <fstream>
namespace fs=std::filesystem;
namespace {
std::string utf8(const std::wstring&w) {
  const int n=WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);
  std::string s(n>0?n:0,'\0'); if (n>0) WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),&s[0],n,nullptr,nullptr);
  return s;
}
std::wstring wide(const std::string&s) {
  const int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0'); if (n>0) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
bool full() {
  HANDLE t=nullptr; TOKEN_ELEVATION e{}; DWORD n=0;
  if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&t)) return false;
  const bool ok=GetTokenInformation(t,TokenElevation,&e,sizeof e,&n);
  CloseHandle(t); return ok&&e.TokenIsElevated;
}
std::wstring sys32() {wchar_t b[MAX_PATH+1]=L""; GetSystemDirectoryW(b,MAX_PATH); return b;}
struct ran {std::string why,say; DWORD code=0;};
ran run(std::wstring line,const std::atomic<bool>&stop) {
  ran r;
  wchar_t dir[MAX_PATH+1]=L"",path[MAX_PATH+1]=L"";
  SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
  HANDLE f=INVALID_HANDLE_VALUE;
  if (GetTempPathW(MAX_PATH,dir)&&GetTempFileNameW(dir,L"cis",0,path))
    f=CreateFileW(path,GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
  if (f==INVALID_HANDLE_VALUE) {r.why="no temporary file"; return r;}
  STARTUPINFOW si{}; si.cb=sizeof si; si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; si.hStdOutput=si.hStdError=f;
  PROCESS_INFORMATION p{};
  HANDLE job=CreateJobObjectW(nullptr,nullptr);        // to end all of it when it takes too long
  if (!CreateProcessW(nullptr,&line[0],nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,nullptr,&si,&p)) {
    r.why="Windows error "+std::to_string(GetLastError()); CloseHandle(f); if (job) CloseHandle(job); return r;
  }
  if (job) AssignProcessToJobObject(job,p.hProcess);
  ResumeThread(p.hThread);
  DWORD w=WAIT_TIMEOUT;
  for (int i=0;i<30*60*5&&w==WAIT_TIMEOUT&&!stop;i++) w=WaitForSingleObject(p.hProcess,200);
  if (w==WAIT_TIMEOUT&&!stop) {if (job) TerminateJobObject(job,1); else TerminateProcess(p.hProcess,1); r.why="it took longer than 30 minutes";}
  GetExitCodeProcess(p.hProcess,&r.code);
  CloseHandle(p.hThread); CloseHandle(p.hProcess); if (job) CloseHandle(job);
  HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
  if (h!=INVALID_HANDLE_VALUE) {
    LARGE_INTEGER s{}; GetFileSizeEx(h,&s); s.QuadPart=s.QuadPart>4096?s.QuadPart-4096:0; SetFilePointerEx(h,s,nullptr,FILE_BEGIN);
    char b[4096]; DWORD n=0; if (ReadFile(h,b,sizeof b,&n,nullptr)) r.say=sw_tail(std::string(b,n));
    CloseHandle(h);
  }
  CloseHandle(f);
  return r;
}
std::string hex(DWORD c) {char b[16]; snprintf(b,sizeof b,"0x%08lX",(unsigned long)c); return b;}
// the exit code of windows installer, which many others use too
std::string msi(const ran&r,std::string&note) {
  if (!r.why.empty()) return r.why;
  if (r.code==3010||r.code==1641) {note="restart"; return "";}
  if (r.code==0||r.code==1638) return "";              // 1638: another version is there already
  if (r.code==1605||r.code==1614) return "not installed";
  if (r.code==1618) return "another installation is running";
  return "it ended with code "+std::to_string((int)r.code)+(r.say.empty()?"":": "+r.say);
}
// a service cannot start winget through its alias, so from its folder
std::wstring winget() {
  std::wstring best; FILETIME at{};
  wchar_t pf[MAX_PATH]=L""; GetEnvironmentVariableW(L"ProgramW6432",pf,MAX_PATH); if (!*pf) GetEnvironmentVariableW(L"ProgramFiles",pf,MAX_PATH);
  const std::wstring dir=std::wstring(pf)+L"\\WindowsApps\\"; WIN32_FIND_DATAW d;
  std::wstring libs;                         // what it needs is on the path only for users
  for (const wchar_t*m:{L"Microsoft.VCLibs.140.00*_8wekyb3d8bbwe",L"Microsoft.DesktopAppInstaller_*_8wekyb3d8bbwe"}) {
    HANDLE h=FindFirstFileW((dir+m).c_str(),&d); if (h==INVALID_HANDLE_VALUE) continue;
    do {
      const std::wstring p=dir+d.cFileName;
      if (std::wstring(d.cFileName).find(L"VCLibs")!=std::wstring::npos) {if (p.find(L"_x86_")==std::wstring::npos&&p.find(L"_arm_")==std::wstring::npos) libs+=L";"+p; continue;}
      if (GetFileAttributesW((p+L"\\winget.exe").c_str())==INVALID_FILE_ATTRIBUTES) continue;
      if (best.empty()||CompareFileTime(&d.ftCreationTime,&at)>0) {best=p+L"\\winget.exe"; at=d.ftCreationTime;}
    } while (FindNextFileW(h,&d));
    FindClose(h);
  }
  static bool once=false;
  if (!once&&!libs.empty()) {
    once=true; std::wstring p(32767,L'\0'); p.resize(GetEnvironmentVariableW(L"PATH",&p[0],32767));
    SetEnvironmentVariableW(L"PATH",(p+libs).c_str());
  }
  return best;
}
std::string get(HKEY k,const wchar_t*v) {
  wchar_t b[2048]; DWORD n=sizeof b;
  return RegGetValueW(k,nullptr,v,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,b,&n)==ERROR_SUCCESS?utf8(b):"";
}
struct entry {std::wstring key; REGSAM view=0; std::string quiet,plain; bool msi=false;};
bool look(const std::string&name,entry&e) {
  for (REGSAM v:{(REGSAM)KEY_WOW64_64KEY,(REGSAM)KEY_WOW64_32KEY}) {
    HKEY all=nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall",0,KEY_READ|v,&all)!=ERROR_SUCCESS) continue;
    wchar_t n[256]; bool got=false;
    for (DWORD i=0,z=256;!got&&RegEnumKeyExW(all,i,n,&z,nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS;i++,z=256) {
      HKEY k=nullptr; if (RegOpenKeyExW(all,n,0,KEY_READ|v,&k)!=ERROR_SUCCESS) continue;
      if (get(k,L"DisplayName")==name) {
        DWORD m=0,s=sizeof m; RegGetValueW(k,nullptr,L"WindowsInstaller",RRF_RT_REG_DWORD,nullptr,&m,&s);
        e={n,v,get(k,L"QuietUninstallString"),get(k,L"UninstallString"),m==1&&n[0]==L'{'}; got=true;
      }
      RegCloseKey(k);
    }
    RegCloseKey(all);
    if (got) return true;
  }
  return false;
}
// the program at the front of a command line, with or without quotes
std::wstring exe_of(const std::string&s) {
  if (!s.empty()&&s[0]=='"') return wide(s.substr(1,s.find('"',1)-1));
  std::string l=s; for (char&c:l) if (c>='A'&&c<='Z') c=(char)(c+32);
  const size_t p=l.find(".exe"); return wide(p==std::string::npos?s:s.substr(0,p+4));
}
bool nsis(const std::wstring&exe) {
  std::ifstream f(fs::path(exe),std::ios::binary); std::string s(1024*1024,'\0');
  f.read(&s[0],(std::streamsize)s.size()); s.resize((size_t)f.gcount());
  return s.find("NullsoftInst")!=std::string::npos||s.find("Nullsoft.NSIS")!=std::string::npos;
}
std::string remove(const std::string&name,const std::atomic<bool>&stop,std::string&note) {
  entry e; if (!look(name,e)) return "not installed";
  std::string why;
  if (e.msi) why=msi(run(L"\""+sys32()+L"\\msiexec.exe\" /x "+e.key+L" /qn /norestart",stop),note);
  else {
    std::wstring c; const std::wstring x=exe_of(e.plain);
    if (!e.quiet.empty()) c=wide(e.quiet);
    else if (e.key.size()>4&&e.key.compare(e.key.size()-4,4,L"_is1")==0) c=L"\""+x+L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART";
    else if (!x.empty()&&nsis(x)) c=L"\""+x+L"\" /S";
    else return "it can only be removed at the computer itself";
    why=msi(run(c,stop),note);
  }
  if (!why.empty()) return why;
  // many go on in a copy of themselves
  entry t; for (int i=0;i<120&&!stop;i++) {if (!look(name,t)) return ""; Sleep(500);}
  return note=="restart"?"":"it is still there";
}
}
std::string sw_do(const sw_order&o,const fs::path&file,const std::atomic<bool>&stop,std::string&note) {
  if (!full()) return "the helper has no full rights";
  const bool del=o.op=="remove";
  if (o.kind=="name") return del?remove(o.what,stop,note):"unknown action";
  if (o.kind=="file") {
    if (del) return "not possible";
    std::wstring x=file.extension().wstring(); for (wchar_t&c:x) if (c>=L'A'&&c<=L'Z') c=(wchar_t)(c+32);
    const std::wstring a=o.args.empty()?L"":L" "+wide(o.args);
    if (x==L".msi") return msi(run(L"\""+sys32()+L"\\msiexec.exe\" /i \""+file.wstring()+L"\" /qn /norestart"+a,stop),note);
    if (x==L".exe") return msi(run(L"\""+file.wstring()+L"\""+a,stop),note);
    return "this file is not for this system";
  }
  if (!sw_name_ok(o.what)) return "not a package name";
  const std::wstring w=winget(); if (w.empty()) return "winget is not on this computer";
  const std::wstring c=L"\""+w+L"\" "+(del?L"uninstall":L"install")+L" --id "+wide(o.what)+L" --exact --silent --disable-interactivity --accept-source-agreements --source winget"
    +(del?L"":L" --scope machine --accept-package-agreements");
  const ran r=run(c,stop);
  if (!r.why.empty()) return r.why;
  switch (r.code) {
    case 0: case 0x8A15002B: case 0x8A150061: return "";      // is there already, and nothing newer
    case 0x8A150109: case 0x8A15010A: note="restart"; return "";
    case 0x8A150014: return del?"not installed":"winget does not know this package";
    case 0x8A150010: return "this package has no installer for all users";
    case 0x8A150102: return "another installation is running";
  }
  return "winget: "+hex(r.code)+(r.say.empty()?"":" "+r.say);
}
