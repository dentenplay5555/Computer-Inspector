#include "receive.hpp"
#include "common/filer.hpp"
#include "common/file_proto.hpp"
#include <mbedtls/sha256.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <wtsapi32.h>
#else
#include <unistd.h>
#endif
namespace fs=std::filesystem;

bool is_student(std::string&why) {
#ifdef _WIN32
  // started with somebody else's password, the agent would put it into that person's folder
  wchar_t me[257]=L""; DWORD n=257; LPWSTR who=nullptr; DWORD b=0;
  if (GetUserNameW(me,&n)&&WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSUserName,&who,&b)&&who) {
    const bool other=*who&&_wcsicmp(me,who)!=0;
    WTSFreeMemory(who);
    if (other) {why="the agent runs as another user than the student"; return false;}
  }
#else
  if (geteuid()==0) {why="the agent runs as root, not as the student"; return false;}
#endif
  return true;
}
namespace {
// the student's downloads folder; why when there is none
fs::path downloads(std::string&why) {
  fs::path d;
  if (!is_student(why)) return d;
#ifdef _WIN32
  const GUID DOWNLOADS={0x374DE290,0x123F,0x4565,{0x91,0x64,0x39,0xC4,0x92,0x5E,0x46,0x7B}};
  PWSTR p=nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(DOWNLOADS,KF_FLAG_CREATE,nullptr,&p))&&p) d=p;
  CoTaskMemFree(p);
#else
  const char*h=std::getenv("HOME");
  if (!h||!*h) {why="no home folder"; return d;}
  d=fs::path(h)/"Downloads";
#ifndef __APPLE__
  const char*c=std::getenv("XDG_CONFIG_HOME");  // the folder has another name in other languages
  std::ifstream f(c&&*c?fs::path(c)/"user-dirs.dirs":fs::path(h)/".config/user-dirs.dirs");
  for (std::string l;std::getline(f,l);) {
    const std::string k="XDG_DOWNLOAD_DIR=\"";
    if (l.rfind(k,0)!=0||l.back()!='"') continue;
    l=l.substr(k.size(),l.size()-k.size()-1);
    if (l.rfind("$HOME/",0)==0) d=fs::path(h)/l.substr(6);
    else if (!l.empty()&&l[0]=='/') d=l;
  }
#endif
#endif
  std::error_code e;
  if (!d.empty()) fs::create_directories(d,e);
  if (d.empty()||!fs::is_directory(d,e)) {why="no downloads folder"; return {};}
  return d;
}
bool ours(const std::string&n) {              // "ci-<id>.part"
  return n.size()==3+fp::FID+5&&n.rfind("ci-",0)==0&&n.compare(3+fp::FID,5,".part")==0
    &&n.substr(3,fp::FID).find_first_not_of("0123456789abcdef")==std::string::npos;
}
}

struct Receiver::sum {
  mbedtls_sha256_context c;
  sum() {mbedtls_sha256_init(&c); mbedtls_sha256_starts(&c,0);}
  ~sum() {mbedtls_sha256_free(&c);}
  std::string end() {
    unsigned char h[32]; mbedtls_sha256_finish(&c,h);
    std::string s; for (unsigned char b:h) {s+="0123456789abcdef"[b>>4]; s+="0123456789abcdef"[b&15];}
    return s;
  }
};
Receiver::Receiver(std::function<void(const std::string&,uint64_t)> get,std::function<void(const std::string&,const std::string&,const std::string&)> done,std::function<void(const std::string&,const std::string&)> notice)
  :get_(std::move(get)),done_(std::move(done)),notice_(std::move(notice)) {}
Receiver::~Receiver() {std::lock_guard<std::mutex> l(mu_); close();}

void Receiver::close() {
  if (out_.is_open()) out_.close();
  std::error_code e;
  if (!tmp_.empty()) fs::remove(tmp_,e);
  tmp_.clear(); cur_={}; at_=0; sum_.reset();
}
void Receiver::set(const std::vector<offer>&all) {
  std::lock_guard<std::mutex> l(mu_);
  wait_.clear();
  bool still=false;
  for (auto&o:all) {
    if (o.id.size()!=fp::FID||o.id.find_first_not_of("0123456789abcdef")!=std::string::npos) continue;
    auto x=over_.find(o.id);
    if (x!=over_.end()) done_(o.id,x->second.first,x->second.second);
    else if (o.id==cur_.id) still=true;
    else wait_.push_back(o);
  }
  if (!cur_.id.empty()&&!still) {std::cout<<"File cancelled: "<<cur_.name<<std::endl; close();}
  if (still) get_(cur_.id,at_);              // after a lost connection; a piece that comes twice does not count
  else next();
}
void Receiver::next() {
  while (cur_.id.empty()&&!wait_.empty()) {
    cur_=wait_.front(); wait_.erase(wait_.begin());
    cur_.name=fp::safe_name(cur_.name);       // checked here too, whatever the server sends
    std::string why;
    if (cur_.dir.empty()) {if (notice_) dir_=downloads(why); else why="no downloads folder";}
    else if (real_folder(cur_.dir)!=cur_.dir) why="the folder has changed, open it again";
    else dir_=fs::u8path(cur_.dir);
    if (!why.empty()) {fail(why); continue;}
    if (cur_.name.empty()||cur_.size>fp::MAX_FILE) {fail("bad file"); continue;}
    std::error_code e;
    std::vector<fs::path> old;                // left behind when the computer was turned off
    for (auto&x:fs::directory_iterator(dir_,e)) {
#ifdef _WIN32
      const std::string n=x.path().filename().u8string();
#else
      const std::string n=x.path().filename().string();
#endif
      if (ours(n)) old.push_back(x.path());
    }
    for (auto&x:old) fs::remove(x,e);
    const auto sp=fs::space(dir_,e);
    if (!e&&sp.available<cur_.size+200ull*1024*1024) {fail("the disk is full"); continue;}
    tmp_=dir_/("ci-"+cur_.id+".part");
    out_.clear(); out_.open(tmp_,std::ios::binary|std::ios::trunc);
    if (!out_) {fail("cannot write to that folder"); continue;}
    sum_=std::make_unique<sum>(); at_=0;
    std::cout<<"File from the teacher: "<<cur_.name<<" ("<<cur_.size<<" bytes)"<<std::endl;
    if (!cur_.size) finish();
    else get_(cur_.id,0);
  }
}
void Receiver::piece(const std::string&bin) {
  std::string id; uint64_t at=0;
  if (!fp::unpack(bin,id,at)) return;
  std::lock_guard<std::mutex> l(mu_);
  const size_t n=bin.size()-fp::HDR;
  if (cur_.id.empty()||id!=cur_.id||at!=at_||!n||n>cur_.size-at_) return;
  if (!out_.write(bin.data()+fp::HDR,(std::streamsize)n)) {fail("cannot write to that folder"); next(); return;}
  mbedtls_sha256_update(&sum_->c,(const unsigned char*)bin.data()+fp::HDR,n);
  at_+=n;
  if (at_<cur_.size) {get_(cur_.id,at_); return;}
  finish();
  next();
}
void Receiver::fail(const std::string&why) {
  const offer o=cur_;
  std::cout<<"File not saved: "<<o.name<<": "<<why<<std::endl;
  close();
  over_[o.id]={why,""};
  done_(o.id,why,"");
}
void Receiver::finish() {
  out_.close();
  if (!out_) return fail("cannot write to that folder");
  if (sum_->end()!=cur_.sha) return fail("it arrived damaged");
  // "a.pdf", "a (2).pdf", ...: what is there already stays
  const size_t dot=cur_.name.rfind('.');
  const std::string a=cur_.name.substr(0,dot),b=dot==std::string::npos?"":cur_.name.substr(dot);
  std::error_code e;
  std::string name; fs::path to;
  for (int i=1;i<1000;i++) {
    name=i==1?cur_.name:a+" ("+std::to_string(i)+")"+b;
    to=dir_/fs::u8path(name);
    if (!fs::exists(fs::symlink_status(to,e))) break;
    to.clear();
  }
  if (to.empty()) return fail("too many files with this name");
  fs::rename(tmp_,to,e);
  if (e) return fail("cannot write to that folder");
  tmp_.clear();
  const std::string id=cur_.id;
  const bool quiet=!cur_.dir.empty();
  close();
  std::cout<<"File saved: "<<name<<std::endl;
  over_[id]={"",name};
  if (!quiet) {fresh_.push_back(name); quiet_=0;}
  done_(id,"",name);
}
void Receiver::tick() {
  std::lock_guard<std::mutex> l(mu_);
  if (!notice_||fresh_.empty()||!cur_.id.empty()||++quiet_<3) return;
  const std::string n=std::to_string(fresh_.size());
  if (fresh_.size()==1) notice_("Computer Inspector","คุณครูได้ส่งไฟล์ "+fresh_[0]+" ไฟล์ถูกบันทึกไว้ในโฟลเดอร์ดาวน์โหลด\nYour teacher has sent "+fresh_[0]+". It has been saved in your Downloads folder.");
  else notice_("Computer Inspector","คุณครูได้ส่งไฟล์จำนวน "+n+" ไฟล์ ไฟล์ถูกบันทึกไว้ในโฟลเดอร์ดาวน์โหลด\nYour teacher has sent "+n+" files. They have been saved in your Downloads folder.");
  fresh_.clear();
}
