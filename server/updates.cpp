#include "updates.hpp"
#include "common/keys.hpp"
#include "common/updater.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>
namespace fs=std::filesystem;

updates::updates()=default;
updates::~updates() {std::error_code e; if (!id_.empty()) fs::remove(dir_/"upload",e);}
fs::path updates::path(const build&b) const {return dir_/(b.kind+"-"+b.os+"-"+b.arch);}
bool updates::what(const fs::path&p,build&b) {
  static const std::set<std::string> KIND={"agent","helper"},OS={"windows","macos","linux"},ARCH={"x64","arm64"};
  std::ifstream f(p,std::ios::binary);
  std::string s((std::istreambuf_iterator<char>(f)),{});
  const std::string a=std::string("CI-BUILD")+"|";
  for (size_t i=s.find(a);i!=std::string::npos;i=s.find(a,i+1)) {
    std::string w[4]; size_t k=0;
    for (size_t j=i+a.size();j<s.size()&&j<i+60&&k<4;j++) if (s[j]=='|') k++; else w[k]+=s[j];
    if (KIND.count(w[0])&&OS.count(w[1])&&ARCH.count(w[2])&&w[3].rfind("END",0)==0) {b.kind=w[0]; b.os=w[1]; b.arch=w[2]; b.size=s.size(); return true;}
  }
  return false;
}
void updates::open(const fs::path&dir) {
  std::lock_guard<std::mutex> l(mu_);
  std::error_code e;
  dir_=dir; v_.clear();
  fs::create_directories(dir_,e);
  fs::permissions(dir_,fs::perms::owner_all,e);
  fs::remove(dir_/"upload",e);
  for (auto&x:fs::directory_iterator(dir_,e)) {
    build b; std::error_code e2;
    if (!x.is_regular_file(e2)||x.file_size(e2)>Updater::MOST||!what(x.path(),b)||path(b)!=x.path()) continue;
    b.sha=Updater::sha_of(x.path());
    b.at=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()
      -std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now()-fs::last_write_time(x.path(),e2)).count();
    if (!b.sha.empty()) v_.push_back(b);
  }
}
std::vector<updates::build> updates::list() const {std::lock_guard<std::mutex> l(mu_); return v_;}
bool updates::find(const std::string&kind,const std::string&os,const std::string&arch,build&b) const {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&x:v_) if (x.kind==kind&&x.os==os&&x.arch==arch) {b=x; return true;}
  return false;
}
std::string updates::begin(const std::string&by,uint64_t size,std::string&id) {
  std::lock_guard<std::mutex> l(mu_);
  if (!size||size>Updater::MOST) return "size";
  std::error_code e;
  const auto sp=fs::space(dir_,e);
  if (e||sp.available<size+512ull*1024*1024) return "disk";
  if (!std::ofstream(dir_/"upload",std::ios::binary|std::ios::trunc)) return "disk";
  id=id_=rand_hex(8); by_=by; size_=size; have_=0;
  return id.empty()?"disk":"";
}
std::string updates::data(const std::string&by,const std::string&id,uint64_t at,const std::string&d,uint64_t&have,build&b,bool&ready) {
  std::lock_guard<std::mutex> l(mu_);
  ready=false; have=have_;
  if (id.empty()||id!=id_||by!=by_) return "unknown";
  if (at!=have_) return "at";
  if (d.empty()||d.size()>size_-have_) return "size";
  const fs::path p=dir_/"upload";
  std::error_code e;
  {
    std::ofstream o(p,std::ios::binary|std::ios::app);
    if (!o.write(d.data(),(std::streamsize)d.size())||!o.flush()) {o.close(); fs::remove(p,e); id_.clear(); return "disk";}
  }
  have=have_+=d.size();
  if (have_<size_) return "";
  id_.clear();
  if (!what(p,b)) {fs::remove(p,e); return "not a program";}
  b.sha=Updater::sha_of(p);
  b.at=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  fs::rename(p,path(b),e);
  if (e||b.sha.empty()) {fs::remove(p,e); return "disk";}
  v_.erase(std::remove_if(v_.begin(),v_.end(),[&](const build&x){return path(x)==path(b);}),v_.end());
  v_.push_back(b);
  ready=true;
  return "";
}
bool updates::drop(const std::string&kind,const std::string&os,const std::string&arch) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto i=v_.begin();i!=v_.end();++i) if (i->kind==kind&&i->os==os&&i->arch==arch) {
    std::error_code e; fs::remove(path(*i),e);
    v_.erase(i);
    return true;
  }
  return false;
}
std::string updates::piece(const build&b,uint64_t at) const {
  std::lock_guard<std::mutex> l(mu_);
  if (std::none_of(v_.begin(),v_.end(),[&](const build&x){return x.sha==b.sha&&path(x)==path(b);})||at>=b.size) return "";
  std::string s(1,'U');
  for (int i=7;i>=0;i--) s+=(char)(at>>(8*i)&0xff);
  std::string d((size_t)std::min<uint64_t>(Updater::PIECE,b.size-at),'\0');
  std::ifstream f(path(b),std::ios::binary);
  if (!f.seekg((std::streamoff)at)||!f.read(&d[0],(std::streamsize)d.size())) return "";
  return s+d;
}
