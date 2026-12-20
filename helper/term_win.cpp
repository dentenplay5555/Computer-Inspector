// windows: a pseudo console (windows 10 1809 and later) with powershell in it. run as a service
// it may start programs as any account of this pc without knowing a password
#include "term.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define SECURITY_WIN32
#include <winsock2.h>
#include <windows.h>
#include <lm.h>
#include <ntsecapi.h>
#include <sddl.h>
#include <userenv.h>
#include <wtsapi32.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif
static std::wstring wide(const std::string&s) {
  const int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
  std::wstring w(n>0?n:0,L'\0');
  if (n>0) MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),&w[0],n);
  return w;
}
static std::string utf8(const std::wstring&w) {
  const int n=WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);
  std::string s(n>0?n:0,'\0');
  if (n>0) WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),&s[0],n,nullptr,nullptr);
  return s;
}
struct handle {
  HANDLE h=nullptr;
  handle()=default; handle(const handle&)=delete; handle&operator=(const handle&)=delete;
  ~handle() {reset();}
  void reset(HANDLE n=nullptr) {if (h&&h!=INVALID_HANDLE_VALUE) CloseHandle(h); h=n;}
};
static bool am_system() {
  BYTE sid[SECURITY_MAX_SID_SIZE]; DWORD n=sizeof sid; BOOL yes=FALSE;
  return CreateWellKnownSid(WinLocalSystemSid,nullptr,sid,&n)&&CheckTokenMembership(nullptr,sid,&yes)&&yes;
}
static std::wstring my_name() {wchar_t b[300]; DWORD n=300; return GetUserNameW(b,&n)?b:L"";}
// the group's name is in windows' own language
static std::wstring admins() {
  BYTE sid[SECURITY_MAX_SID_SIZE]; DWORD n=sizeof sid; wchar_t a[256],d[256]; DWORD an=256,dn=256; SID_NAME_USE u;
  return CreateWellKnownSid(WinBuiltinAdministratorsSid,nullptr,sid,&n)&&LookupAccountSidW(nullptr,sid,a,&an,d,&dn,&u)?a:L"Administrators";
}
static bool is_admin(const std::wstring&name) {
  LOCALGROUP_USERS_INFO_0*g=nullptr; DWORD n=0,all=0; bool yes=false;
  const std::wstring want=admins();
  if (NetUserGetLocalGroups(nullptr,name.c_str(),0,LG_INCLUDE_INDIRECT,(LPBYTE*)&g,MAX_PREFERRED_LENGTH,&n,&all)==NERR_Success)
    for (DWORD i=0;i<n;i++) yes=yes||!_wcsicmp(g[i].lgrui0_name,want.c_str());
  if (g) NetApiBufferFree(g);
  return yes;
}
// signed-in people: name -> session, the one at the screen first
static std::map<std::wstring,DWORD> sessions() {
  std::map<std::wstring,DWORD> m;
  WTS_SESSION_INFOW*s=nullptr; DWORD n=0;
  if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE,0,1,&s,&n)) return m;
  for (int pass=0;pass<2;pass++) for (DWORD i=0;i<n;i++) {
    if ((s[i].State==WTSActive)!=(pass==0)) continue;
    LPWSTR u=nullptr; DWORD k=0;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,s[i].SessionId,WTSUserName,&u,&k)&&u&&*u) m.emplace(u,s[i].SessionId);
    if (u) WTSFreeMemory(u);
  }
  WTSFreeMemory(s);
  return m;
}
static const char SYS[]="SYSTEM";

std::vector<account> term_accounts() {
  std::vector<account> v;
  const auto in=sessions();
  if (!am_system()) {const std::wstring me=my_name(); return {{utf8(me),is_admin(me),true}};}
  USER_INFO_1*u=nullptr; DWORD n=0,all=0,at=0; NET_API_STATUS st;
  do {
    st=NetUserEnum(nullptr,1,FILTER_NORMAL_ACCOUNT,(LPBYTE*)&u,MAX_PREFERRED_LENGTH,&n,&all,&at);
    if (st==NERR_Success||st==ERROR_MORE_DATA)
      for (DWORD i=0;i<n;i++) if (!(u[i].usri1_flags&UF_ACCOUNTDISABLE)) v.push_back({utf8(u[i].usri1_name),is_admin(u[i].usri1_name),false});
    if (u) {NetApiBufferFree(u); u=nullptr;}
  } while (st==ERROR_MORE_DATA);
  // people of the school's domain are no accounts of this pc: only while they are signed in
  for (auto&[name,s]:in) {
    bool have=false;
    for (auto&a:v) if (!_wcsicmp(wide(a.name).c_str(),name.c_str())) have=a.here=true;
    if (!have) v.push_back({utf8(name),false,true});
  }
  v.push_back({SYS,true,false});
  std::stable_sort(v.begin(),v.end(),[](const account&a,const account&b){
    auto k=[](const account&x){return x.name==SYS?1:x.admin?0:2;}; return k(a)<k(b);});
  if (v.size()>200) v.resize(200);
  return v;
}

// a token for an account of this pc without its password ("service for user", as scheduled
// tasks use it). only the system itself may ask for one. it has no access to other computers
static bool s4u(const std::wstring&name,handle&out,std::string&why) {
  HANDLE lsa=nullptr; LSA_OPERATIONAL_MODE mode;
  char pn[]="ComputerInspector"; LSA_STRING ps{(USHORT)(sizeof pn-1),sizeof pn,pn};
  handle me; OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY,&me.h);
  TOKEN_PRIVILEGES tp{}; tp.PrivilegeCount=1; tp.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
  if (LookupPrivilegeValueW(nullptr,L"SeTcbPrivilege",&tp.Privileges[0].Luid)) AdjustTokenPrivileges(me.h,FALSE,&tp,0,nullptr,nullptr);
  if (LsaRegisterLogonProcess(&ps,&lsa,&mode)!=0) {why="not allowed to sign in as another account"; return false;}
  char mn[]=MSV1_0_PACKAGE_NAME; LSA_STRING ms{(USHORT)(sizeof mn-1),sizeof mn,mn}; ULONG pack=0;
  LsaLookupAuthenticationPackage(lsa,&ms,&pack);
  const wchar_t dom[]=L".";
  std::vector<BYTE> b(sizeof(MSV1_0_S4U_LOGON)+(name.size()+2)*sizeof(wchar_t));
  auto*l=reinterpret_cast<MSV1_0_S4U_LOGON*>(b.data());
  l->MessageType=MsV1_0S4ULogon;
  auto put=[](UNICODE_STRING&u,BYTE*at,const wchar_t*s,size_t n){u.Buffer=(PWSTR)at; u.Length=u.MaximumLength=(USHORT)(n*sizeof(wchar_t)); std::memcpy(at,s,n*sizeof(wchar_t));};
  put(l->UserPrincipalName,b.data()+sizeof *l,name.c_str(),name.size());
  put(l->DomainName,b.data()+sizeof *l+name.size()*sizeof(wchar_t),dom,1);
  TOKEN_SOURCE src{}; std::memcpy(src.SourceName,"CInspect",8); AllocateLocallyUniqueId(&src.SourceIdentifier);
  void*prof=nullptr; ULONG pl=0; LUID id{}; QUOTA_LIMITS q{}; NTSTATUS sub=0;
  const NTSTATUS r=LsaLogonUser(lsa,&ps,Network,pack,b.data(),(ULONG)b.size(),nullptr,&src,&prof,&pl,&id,&out.h,&q,&sub);
  if (prof) LsaFreeReturnBuffer(prof);
  LsaDeregisterLogonProcess(lsa);
  if (r!=0) {why="Windows refused to sign in as this account (error "+std::to_string(LsaNtStatusToWinError(r))+")"; return false;}
  return true;
}

namespace {
typedef HRESULT (WINAPI*create_fn)(COORD,HANDLE,HANDLE,DWORD,void**);
typedef HRESULT (WINAPI*size_fn)(void*,COORD);
typedef void (WINAPI*close_fn)(void*);
template<class T> T kernel(const char*n) {return reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),n)));}

class con:public Term {
public:
  handle in,out,proc,job,token; void*pc=nullptr; HANDLE profile=nullptr;
  std::thread wait;
  ~con() override {
    end();
    std::thread drain([this]{char b[4096]; DWORD n; while (ReadFile(out.h,b,sizeof b,&n,nullptr)&&n) {}});
    if (wait.joinable()) wait.join();
    close_pc();
    drain.join();
    if (profile) UnloadUserProfile(token.h,profile);
  }
  void close_pc() {
    std::lock_guard<std::mutex> l(m_);
    if (pc) kernel<close_fn>("ClosePseudoConsole")(pc);
    pc=nullptr;
  }
  // the console stays open after the shell ended until it is closed: that is this thread's work
  void watch() {wait=std::thread([this]{WaitForSingleObject(proc.h,INFINITE); if (job.h) TerminateJobObject(job.h,0); close_pc();});}
  size_t read(char*b,size_t n) override {DWORD k=0; return ReadFile(out.h,b,(DWORD)n,&k,nullptr)?k:0;}
  void write(const std::string&s) override {
    for (size_t at=0;at<s.size();) {DWORD k=0; if (!WriteFile(in.h,s.data()+at,(DWORD)std::min<size_t>(s.size()-at,4096),&k,nullptr)||!k) return; at+=k;}
  }
  void size(int c,int r) override {
    std::lock_guard<std::mutex> l(m_);
    if (pc) kernel<size_fn>("ResizePseudoConsole")(pc,COORD{(SHORT)c,(SHORT)r});
  }
  void end() override {if (job.h) TerminateJobObject(job.h,1); if (proc.h) TerminateProcess(proc.h,1);}
private:
  std::mutex m_;
};
}

std::unique_ptr<Term> term_open(const std::string&name,int cols,int rows,std::string&why) {
  auto fail=[&](const std::string&s){why=s+" (error "+std::to_string(GetLastError())+")"; return nullptr;};
  const auto create=kernel<create_fn>("CreatePseudoConsole");
  if (!create) {why="needs Windows 10 version 1809 or later"; return nullptr;}
  bool known=false;
  for (auto&a:term_accounts()) known=known||a.name==name;
  if (!known) {why="unknown account"; return nullptr;}
  auto t=std::make_unique<con>();
  const std::wstring who=wide(name);
  const bool sys=am_system();
  bool desk=false;                           // signed in at the pc now
  if (sys&&name==SYS) {
    handle me;
    if (!OpenProcessToken(GetCurrentProcess(),TOKEN_ALL_ACCESS,&me.h)||!DuplicateTokenEx(me.h,TOKEN_ALL_ACCESS,nullptr,SecurityImpersonation,TokenPrimary,&t->token.h)) return fail("no token");
  } else if (sys) {
    const auto in=sessions();
    for (auto&[n,s]:in) if (!desk&&!_wcsicmp(n.c_str(),who.c_str())) desk=WTSQueryUserToken(s,&t->token.h)!=0;
    if (!desk&&!s4u(who,t->token,why)) return nullptr;
    // an administrator's ordinary token is the one without rights: take the other one
    TOKEN_ELEVATION_TYPE et=TokenElevationTypeDefault; DWORD n=0;
    if (GetTokenInformation(t->token.h,TokenElevationType,&et,sizeof et,&n)&&et==TokenElevationTypeLimited) {
      TOKEN_LINKED_TOKEN lt{};
      if (GetTokenInformation(t->token.h,TokenLinkedToken,&lt,sizeof lt,&n)) t->token.reset(lt.LinkedToken);
    }
    handle prim;
    if (DuplicateTokenEx(t->token.h,TOKEN_ALL_ACCESS,nullptr,SecurityImpersonation,TokenPrimary,&prim.h)) std::swap(prim.h,t->token.h);
    // their own sign-in, but not their screen: the console is in the service's session, and
    // windows does not carry ctrl+c from one session to another
    DWORD mine=0;
    if (desk&&(!ProcessIdToSessionId(GetCurrentProcessId(),&mine)||!SetTokenInformation(t->token.h,TokenSessionId,&mine,sizeof mine))) return fail("no session");
    if (!desk) {
      std::wstring u=who; PROFILEINFOW pi{}; pi.dwSize=sizeof pi; pi.dwFlags=PI_NOUI; pi.lpUserName=&u[0];
      if (LoadUserProfileW(t->token.h,&pi)) t->profile=pi.hProfile;
    }
  }
  handle inr,outw;
  if (!CreatePipe(&inr.h,&t->in.h,nullptr,0)||!CreatePipe(&t->out.h,&outw.h,nullptr,0)) return fail("no pipe");
  const HRESULT hr=create(COORD{(SHORT)cols,(SHORT)rows},inr.h,outw.h,0,&t->pc);
  if (FAILED(hr)) {SetLastError((DWORD)hr); return fail("no console");}
  STARTUPINFOEXW si{}; si.StartupInfo.cb=sizeof si;
  // its own handles are none of ours
  si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
  wchar_t none[]=L"";
  if (sys) si.StartupInfo.lpDesktop=none;    // not the service's own
  SIZE_T n=0; InitializeProcThreadAttributeList(nullptr,1,0,&n);
  std::vector<BYTE> al(n); si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(al.data());
  if (!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&n)||!UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,t->pc,sizeof t->pc,nullptr,nullptr)) return fail("no console");
  void*env=nullptr; wchar_t dir[MAX_PATH]=L"",sd[MAX_PATH]=L""; DWORD dl=MAX_PATH;
  GetSystemDirectoryW(sd,MAX_PATH);
  if (t->token.h) {CreateEnvironmentBlock(&env,t->token.h,FALSE); if (name==SYS||!GetUserProfileDirectoryW(t->token.h,dir,&dl)) wcscpy_s(dir,sd);}
  // the whole path: never whatever powershell.exe lies in some folder
  const std::wstring exe=std::wstring(sd)+L"\\WindowsPowerShell\\v1.0\\powershell.exe";
  std::wstring cmd=L"\""+exe+L"\" -NoLogo";
  PROCESS_INFORMATION pi{};
  const DWORD fl=EXTENDED_STARTUPINFO_PRESENT|CREATE_UNICODE_ENVIRONMENT|CREATE_SUSPENDED;
  BOOL ok=t->token.h?CreateProcessAsUserW(t->token.h,exe.c_str(),&cmd[0],nullptr,nullptr,FALSE,fl,env,dir,&si.StartupInfo,&pi)
                    :CreateProcessW(exe.c_str(),&cmd[0],nullptr,nullptr,FALSE,fl,nullptr,nullptr,&si.StartupInfo,&pi);
  const DWORD e=GetLastError();
  DeleteProcThreadAttributeList(si.lpAttributeList);
  if (env) DestroyEnvironmentBlock(env);
  if (!ok) {SetLastError(e); return fail("the shell did not start");}
  t->proc.reset(pi.hProcess);
  // ends with everything started in it
  t->job.reset(CreateJobObjectW(nullptr,nullptr));
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{}; li.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  SetInformationJobObject(t->job.h,JobObjectExtendedLimitInformation,&li,sizeof li);
  if (!AssignProcessToJobObject(t->job.h,pi.hProcess)) t->job.reset();
  ResumeThread(pi.hThread); CloseHandle(pi.hThread);
  t->watch();
  return t;
}
