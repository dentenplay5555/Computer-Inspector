#include "filer.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif
namespace fs=std::filesystem;
using json=nlohmann::json;

namespace {
fs::path P(const std::string&s) {return fs::u8path(s);}
std::string S(const fs::path&p) {return p.u8string();}
std::string say(const std::error_code&e) {
  if (e==std::errc::permission_denied||e==std::errc::operation_not_permitted) return "no permission";
  if (e==std::errc::no_such_file_or_directory) return "not there any more";
  if (e==std::errc::file_exists||e==std::errc::directory_not_empty) return "exists";
  if (e==std::errc::no_space_on_device) return "the disk is full";
#ifdef _WIN32
  if (e.value()==ERROR_SHARING_VIOLATION||e.value()==ERROR_LOCK_VIOLATION) return "a program is using it";
  return "Windows error "+std::to_string(e.value());      // its text would be in the system's own code page
#else
  return e.message();
#endif
}
int64_t time_of(const fs::path&p,std::error_code&e) {
  const auto t=fs::last_write_time(p,e);
  if (e) return 0;
  using namespace std::chrono;
  return duration_cast<milliseconds>(t-fs::file_time_type::clock::now()).count()+duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
std::string home() {
#ifdef _WIN32
  wchar_t h[MAX_PATH]; const DWORD n=GetEnvironmentVariableW(L"USERPROFILE",h,MAX_PATH);
  return n&&n<MAX_PATH?S(fs::path(h)):"";
#else
  const char*h=std::getenv("HOME");
  if (!h||!*h) if (const passwd*p=getpwuid(geteuid())) h=p->pw_dir;
  return h?h:"";
#endif
}
// the folder something is in must be what its name says: a student may have put a link there
// after it was listed. the last part itself may be a link, and is then meant itself
bool place(const std::string&s,fs::path&p,std::string&why) {
  p=P(s).lexically_normal();
  if (s.empty()||!p.is_absolute()) {why="bad path"; return false;}
  if (!p.has_filename()) p=p.parent_path();
  if (p.filename().empty()||p==p.root_path()) {why="not possible with a whole drive"; return false;}
  if (real_folder(S(p.parent_path()))!=S(p.parent_path())) {why="the folder has changed, open it again"; return false;}
  return true;
}
bool name_ok(const std::string&n) {
  if (n.empty()||n.size()>255||n=="."||n=="..") return false;
  for (unsigned char c:n) if (c<0x20||c=='/'
#ifdef _WIN32
    ||std::string("\\:<>\"|?*").find((char)c)!=std::string::npos
#endif
    ) return false;
  return true;
}
// what the system cannot do without
bool vital(const fs::path&p) {
  std::string s=S(p);
#ifdef _WIN32
  for (char&c:s) if (c>='A'&&c<='Z') c=(char)(c+32);
  if (s.size()<3||s[1]!=':') return false;
  s=s.substr(2);
  for (const char*d:{"\\windows","\\program files","\\program files (x86)","\\programdata","\\users","\\recovery","\\system volume information"}) if (s==d) return true;
  return s.rfind("\\windows\\",0)==0&&s.rfind("\\windows\\temp\\",0)!=0;
#else
  for (const char*d:{"/System","/Library","/Applications","/Users","/private","/usr","/bin","/sbin","/lib","/lib64","/etc","/var","/boot","/dev","/proc","/sys","/run","/home","/root","/opt","/private/etc","/private/var","/usr/bin","/usr/lib","/usr/local","/usr/sbin","/usr/share","/var/lib"}) if (s==d) return true;
  for (const char*d:{"/System/","/proc/","/sys/","/dev/","/boot/","/usr/bin/","/usr/lib/","/usr/sbin/"}) if (s.rfind(d,0)==0) return true;
  return false;
#endif
}
bool inside(const fs::path&p,const fs::path&dir) {
  auto a=p.begin(); for (const auto&x:dir) {if (a==p.end()||*a!=x) return false; ++a;}
  return true;
}
// a name that is free in this folder: "a (2).txt"
fs::path free_name(const fs::path&dir,const fs::path&name) {
  std::error_code e;
  for (int i=1;i<1000;i++) {
    const fs::path t=dir/(i==1?name:fs::u8path(S(name.stem())+" ("+std::to_string(i)+")"+S(name.extension())));
    if (!fs::exists(fs::symlink_status(t,e))) return t;
  }
  return {};
}
void put64(std::string&s,uint64_t v) {for (int i=7;i>=0;i--) s+=(char)(v>>(8*i)&0xff);}
}

std::string real_folder(const std::string&dir) {
  std::error_code e;
  const fs::path p=P(dir);
  if (!p.is_absolute()) return "";
  const fs::path r=fs::canonical(p,e);
  return e||!fs::is_directory(r,e)?"":S(r);
}

Filer::Filer(text s,text b,std::function<std::string(const std::string&)> t,other m):say_(std::move(s)),bin_(std::move(b)),trash_(std::move(t)),more_(std::move(m)) {th_=std::thread([this]{run();});}
Filer::~Filer() {
  {std::lock_guard<std::mutex> l(mu_); end_=true;}
  cv_.notify_all();
  th_.join();
}
void Filer::push(const json&m) {
  {
    std::lock_guard<std::mutex> l(mu_);
    if (q_.size()>=50) return;               // the server stops waiting by itself
    q_.push_back(m);
  }
  cv_.notify_all();
}
void Filer::run() {
  std::unique_lock<std::mutex> l(mu_);
  while (true) {
    cv_.wait(l,[&]{return end_||!q_.empty();});
    if (end_) return;
    const json m=q_.front(); q_.pop_front();
    l.unlock();
    std::string raw; json a;
    try {a=one(m,raw);}
    catch (const fs::filesystem_error&e) {a={{"ok",false},{"why",say(e.code())}};}
    catch (const std::exception&) {a={{"ok",false},{"why","error"}};}
    if (!raw.empty()) bin_(raw);
    else {
      a["type"]="fs_ack"; a["n"]=m["n"];
      say_(a.dump(-1,' ',false,json::error_handler_t::replace));
    }
    l.lock();
  }
}

json Filer::one(const json&m,std::string&raw) {
  auto str=[&](const char*k){return m.contains(k)&&m[k].is_string()?m[k].get<std::string>():std::string();};
  auto no=[](const std::string&w){return json{{"ok",false},{"why",w}};};
  const std::string op=str("op");
  std::error_code e; std::string why; fs::path p;
  if (op=="list"&&str("path").empty()) {      // where to start: drives and the usual folders
    json v=json::array();
    auto add=[&](const std::string&kind,const fs::path&x){std::error_code e2; if (fs::is_directory(x,e2)) v.push_back({{"kind",kind},{"path",S(x)}});};
    const fs::path h=P(home());
    if (!h.empty()) {add("home",h); for (const char*d:{"Desktop","Documents","Downloads","Pictures"}) add(d,h/d);}
#ifdef _WIN32
    wchar_t w[MAX_PATH]; GetWindowsDirectoryW(w,MAX_PATH);
    const fs::path users=fs::path(w).root_path()/"Users";
    const DWORD dr=GetLogicalDrives();
    const UINT old=SetErrorMode(SEM_FAILCRITICALERRORS);  // an empty card reader asks nobody
    for (int i=0;i<26;i++) if (dr>>i&1) add("drive",fs::path(std::wstring(1,(wchar_t)(L'A'+i))+L":\\"));
    SetErrorMode(old);
#elif defined(__APPLE__)
    const fs::path users="/Users"; add("drive","/"); add("drives","/Volumes");
#else
    const fs::path users="/home"; add("drive","/"); add("drives","/run/media"); add("drives","/media");
#endif
    add("users",users);
    return {{"ok",true},{"path",""},{"places",v},{"trash",(bool)trash_}};
  }
  if (op=="list") {
    const fs::path d=P(str("path"));
    if (!d.is_absolute()) return no("bad path");
    p=fs::canonical(d,e);
    if (e) return no(say(e));
    if (!fs::is_directory(p,e)) return no("not a folder");
    struct row {std::string name; bool dir,link,hid; uint64_t size; int64_t time;};
    std::vector<row> v; bool more=false;
    fs::directory_iterator it(p,e);
    if (e) return no(say(e));
    for (;it!=fs::directory_iterator();it.increment(e)) {
      if (e) break;
      if (v.size()>=20000) {more=true; break;}
      std::error_code x;
      const fs::path&q=it->path();
      row r{S(q.filename()),false,false,false,0,0};
      r.link=fs::is_symlink(it->symlink_status(x));
      r.dir=it->is_directory(x);
#ifdef _WIN32
      const DWORD a=GetFileAttributesW(q.c_str());
      if (a!=INVALID_FILE_ATTRIBUTES) {r.hid=a&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM); r.link=r.link||(a&FILE_ATTRIBUTE_REPARSE_POINT&&a&FILE_ATTRIBUTE_DIRECTORY);}
#else
      r.hid=r.name[0]=='.';
#endif
      if (!r.dir&&it->is_regular_file(x)) {const auto n=it->file_size(x); r.size=x?0:n;}
      r.time=time_of(q,x);
      v.push_back(std::move(r));
    }
    std::sort(v.begin(),v.end(),[](const row&a,const row&b){return a.dir!=b.dir?a.dir:a.name<b.name;});
    if (v.size()>MOST) {v.resize(MOST); more=true;}
    json l=json::array();
    for (auto&r:v) {
      json o={{"name",r.name},{"time",r.time}};
      if (r.dir) o["dir"]=true; else o["size"]=r.size;
      if (r.link) o["link"]=true;
      if (r.hid) o["hid"]=true;
      l.push_back(o);
    }
    json o={{"ok",true},{"path",S(p)},{"up",p==p.root_path()?"":S(p.parent_path())},{"sep",std::string(1,(char)fs::path::preferred_separator)},{"list",l},{"more",more},{"trash",(bool)trash_}};
    const auto sp=fs::space(p,e);
    if (!e) o["free"]=sp.available;
    return o;
  }
  if (op=="check") {                          // before an upload
    const std::string d=str("path");
    return d.empty()||real_folder(d)!=d?no("the folder has changed, open it again"):json{{"ok",true}};
  }
  if (op=="read") {
    if (!place(str("path"),p,why)) return no(why);
    if (!fs::is_regular_file(p,e)) return no("not a file");
    const uint64_t size=fs::file_size(p,e),at=m.contains("at")&&m["at"].is_number_unsigned()?m["at"].get<uint64_t>():0;
    if (e) return no(say(e));
    if (at>size) return no("the file has changed");
    std::ifstream f(p,std::ios::binary);
    std::string d((size_t)std::min<uint64_t>(PIECE,size-at),'\0');
    if (!f) return no("no permission");
    if (!d.empty()&&(!f.seekg((std::streamoff)at)||!f.read(&d[0],(std::streamsize)d.size()))) return no("cannot be read");
    raw="R"; put64(raw,m["n"].get<uint64_t>()); put64(raw,size); put64(raw,(uint64_t)time_of(p,e)/1000);
    raw+=d;
    return {};
  }
  if (op=="mkdir") {
    if (!name_ok(str("name"))) return no("bad name");
    const std::string d=str("path");
    if (d.empty()||real_folder(d)!=d) return no("the folder has changed, open it again");
    if (!fs::create_directory(P(d)/P(str("name")),e)) return no(e?say(e):"exists");
    return {{"ok",true}};
  }
  if (op=="rename") {
    if (!name_ok(str("name"))) return no("bad name");
    if (!place(str("path"),p,why)) return no(why);
    if (vital(p)) return no("system folder");
    const fs::path t=p.parent_path()/P(str("name"));
    // only the case changes: that is the same file on windows and macos
    const bool same=fs::exists(fs::symlink_status(t,e))&&fs::equivalent(p,t,e);
    if (!same&&fs::exists(fs::symlink_status(t,e))) return no("exists");
    fs::rename(p,t,e);
    return e?no(say(e)):json{{"ok",true}};
  }
  if (op=="delete"||op=="copy"||op=="move") {
    // several things at once; what did not work is told one by one
    json bad=json::array(); int done=0;
    const std::string to=str("to");
    if (op!="delete"&&(to.empty()||real_folder(to)!=to)) return no("the folder has changed, open it again");
    const fs::path dir=P(to);
    if (!m.contains("paths")||!m["paths"].is_array()||m["paths"].empty()||m["paths"].size()>MOST) return no("bad path");
    for (auto&x:m["paths"]) {
      const std::string s=x.is_string()?x.get<std::string>():"";
      auto f=[&](const std::string&w){if (bad.size()<50) bad.push_back({{"name",S(P(s).filename())},{"why",w}}); else bad.back()["why"]="...";};
      why.clear(); e.clear();
      if (!place(s,p,why)) {f(why); continue;}
      if (!fs::exists(fs::symlink_status(p,e))) {f("not there any more"); continue;}
      if (op!="copy"&&vital(p)) {f("system folder"); continue;}
      if (op=="delete") {
        if (trash_) why=trash_(S(p));
        else {fs::remove_all(p,e); if (e) why=say(e);}      // of a link only the link itself
      } else {
        const bool folder=fs::is_directory(fs::symlink_status(p,e));
        if (folder&&inside(dir,p)) {f("a folder cannot go into itself"); continue;}
        if (op=="move"&&p.parent_path()==dir) {done++; continue;}
        const fs::path t=free_name(dir,p.filename());
        const auto how=fs::copy_options::recursive|fs::copy_options::copy_symlinks;
        e.clear();
        if (t.empty()) why="exists";
        else if (op=="copy") fs::copy(p,t,how,e);
        else {
          fs::rename(p,t,e);
          if (e==std::errc::cross_device_link
#ifdef _WIN32
              ||e.value()==ERROR_NOT_SAME_DEVICE
#endif
             ) {e.clear(); fs::copy(p,t,how,e); if (!e) fs::remove_all(p,e);}
        }
        if (e) why=say(e);
      }
      if (why.empty()) done++; else f(why);
    }
    return {{"ok",true},{"done",done},{"bad",bad}};
  }
  return more_?more_(op,m):no("unknown action");
}
