#include "works.hpp"
#include "agent/json.hpp"
#include "common/file_proto.hpp"
#include "common/keys.hpp"
#include <algorithm>
#include <fstream>
#include <set>
namespace fs=std::filesystem;
using json=nlohmann::json;

static bool is_id(const std::string&s) {return s.size()==16&&s.find_first_not_of("0123456789abcdef")==std::string::npos;}
void works::open(const fs::path&dir) {
  std::lock_guard<std::mutex> l(mu_);
  std::error_code e;
  dir_=dir; v_.clear(); up_.clear();
  fs::create_directories(dir_,e);
  fs::permissions(dir_,fs::perms::owner_all,e);
  bool whole=true;
  if (fs::exists(dir_/"log.json",e)) {
    std::ifstream f(dir_/"log.json",std::ios::binary);
    const json j=json::parse(f,nullptr,false);
    whole=j.is_array();
    if (whole) for (auto&x:j) try {
      work w; auto s=[&](const json&o,const char*k){return o.at(k).get<std::string>();};
      w.id=s(x,"id"); w.title=s(x,"title"); w.text=s(x,"text"); w.kind=s(x,"kind"); w.target=s(x,"target"); w.to=s(x,"to"); w.by=s(x,"by"); w.lesson=s(x,"lesson");
      w.at=x.at("at"); w.due=x.at("due"); w.ended=x.at("ended"); w.hard=x.at("hard");
      for (auto&y:x.at("files")) {
        file a{s(y,"f"),s(y,"pc"),s(y,"student"),s(y,"name"),y.at("size"),y.at("at"),y.at("late")};
        if (is_id(a.f)) w.files.push_back(std::move(a)); else whole=false;
      }
      v_.push_back(std::move(w));
    } catch (const json::exception&) {whole=false;}
  }
  // uploads that never ended. a list that could not be read keeps all files: they are the students' work
  if (!whole) {fs::copy_file(dir_/"log.json",dir_/"log.damaged.json",fs::copy_options::skip_existing,e); return;}
  std::set<std::string> known;
  for (auto&w:v_) for (auto&x:w.files) known.insert(x.f);
  std::vector<fs::path> old;
  for (auto&x:fs::directory_iterator(dir_,e)) {const std::string n=x.path().filename().string(); if (is_id(n)&&!known.count(n)) old.push_back(x.path());}
  if (!fs::exists(dir_/"log.damaged.json",e)) for (auto&p:old) fs::remove(p,e);
}
bool works::save() {
  json a=json::array();
  for (auto&w:v_) {
    json f=json::array();
    for (auto&x:w.files) f.push_back({{"f",x.f},{"pc",x.pc},{"student",x.student},{"name",x.name},{"size",x.size},{"at",x.at},{"late",x.late}});
    a.push_back({{"id",w.id},{"title",w.title},{"text",w.text},{"kind",w.kind},{"target",w.target},{"to",w.to},{"by",w.by},{"lesson",w.lesson},{"at",w.at},{"due",w.due},{"ended",w.ended},{"hard",w.hard},{"files",f}});
  }
  const fs::path tmp=dir_/"log.tmp";
  {
    std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
    f<<a.dump(-1,' ',false,json::error_handler_t::replace);
    if (!f.flush()) return false;
  }
  std::error_code e;
  fs::permissions(tmp,fs::perms::owner_read|fs::perms::owner_write,e);
  fs::rename(tmp,dir_/"log.json",e);         // whole or not at all
  return !e;
}
works::work*works::find(const std::string&id) {for (auto&w:v_) if (w.id==id) return &w; return nullptr;}
std::vector<works::work> works::list() const {std::lock_guard<std::mutex> l(mu_); return {v_.begin(),v_.end()};}
bool works::get(const std::string&id,work&o) const {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&w:v_) if (w.id==id) {o=w; return true;}
  return false;
}
bool works::add(work w) {
  std::lock_guard<std::mutex> l(mu_);
  if (v_.size()>=MOST) return false;
  v_.push_front(std::move(w)); save(); return true;
}
bool works::close(const std::string&id,bool on,int64_t now,work&o) {
  std::lock_guard<std::mutex> l(mu_);
  work*w=find(id);
  if (!w) return false;
  if (on) {if (!w->ended) w->ended=now;} else {w->ended=0; if (w->due&&now>=w->due) w->hard=false;}
  o=*w; save(); return true;
}
bool works::drop(const std::string&id,work&o) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=std::find_if(v_.begin(),v_.end(),[&](const work&w){return w.id==id;});
  if (i==v_.end()) return false;
  o=*i; v_.erase(i); save();
  std::error_code e;
  for (auto&x:o.files) fs::remove(dir_/x.f,e);
  for (auto u=up_.begin();u!=up_.end();) if (u->second.id==id) {fs::remove(dir_/u->second.x.f,e); u=up_.erase(u);} else ++u;
  return true;
}
static bool same(const works::file&a,const works::file&b) {return a.pc==b.pc&&a.student==b.student&&a.name==b.name;}
std::string works::begin(const std::string&id,const std::string&pc,const std::string&student,const std::string&name,uint64_t size,int64_t now,std::string&f) {
  std::lock_guard<std::mutex> l(mu_);
  work*w=find(id);
  if (!w||!w->open(now)) return "work closed";
  file x; x.pc=pc; x.student=student; x.name=fp::safe_name(name); x.size=size; x.at=now; x.late=w->due&&now>=w->due;
  if (x.name.empty()) return "name";
  if (!size||size>MAX_FILE) return "size";
  std::error_code e;
  if (auto old=up_.find(pc);old!=up_.end()) {fs::remove(dir_/old->second.x.f,e); up_.erase(old);}
  uint64_t all=size,one=size; size_t n=0;
  for (auto&o:v_) for (auto&y:o.files) {all+=y.size; if (o.id==id) {one+=same(y,x)?0:y.size; n+=y.pc==pc&&!same(y,x);}}
  for (auto&[p,u]:up_) {all+=u.x.size; if (u.id==id) one+=u.x.size;}
  if (n>=MAX_PC) return "too many files";
  const auto sp=fs::space(dir_,e);
  if (one>MAX_ONE||all>MAX_ALL||e||sp.available<size+512ull*1024*1024) return "disk";
  x.f=f=rand_hex(8);
  if (f.empty()||!std::ofstream(dir_/f,std::ios::binary)) return "disk";
  up_[pc]={id,x,0,now};
  return "";
}
bool works::loading(const std::string&pc,const std::string&f) const {std::lock_guard<std::mutex> l(mu_); auto i=up_.find(pc); return i!=up_.end()&&i->second.x.f==f;}
std::string works::piece(const std::string&pc,const std::string&f,uint64_t at,const std::string&d,int64_t now,uint64_t&have,file&done,work&o) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=up_.find(pc);
  have=0;
  if (i==up_.end()||i->second.x.f!=f) return "unknown";
  upload&u=i->second;
  have=u.have;
  if (at!=u.have) return "at";
  std::error_code e;
  if (d.empty()||d.size()>u.x.size-u.have) return "size";
  {
    std::ofstream s(dir_/f,std::ios::binary|std::ios::app);
    if (!s.write(d.data(),(std::streamsize)d.size())||!s.flush()) {s.close(); fs::remove(dir_/f,e); up_.erase(i); return "disk";}
  }
  have=u.have+=d.size(); u.last=now;
  if (u.have<u.x.size) return "";
  // one that was begun in time counts, also when the assignment was closed meanwhile
  const file x=u.x; work*w=find(u.id);
  up_.erase(i);
  if (!w) {fs::remove(dir_/f,e); return "work closed";}
  const std::vector<file> was=w->files;
  auto old=std::find_if(w->files.begin(),w->files.end(),[&](const file&y){return same(y,x);});
  std::string gone;
  if (old!=w->files.end()) {gone=old->f; *old=x;} else w->files.push_back(x);
  if (!save()) {w->files=was; fs::remove(dir_/f,e); return "disk";}      // the older one stays
  if (!gone.empty()) fs::remove(dir_/gone,e);
  done=x; o=*w;
  return "";
}
bool works::read(const std::string&id,const std::string&f,uint64_t at,size_t most,std::string&d,file&r,work&o) const {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&w:v_) if (w.id==id) for (auto&x:w.files) if (x.f==f) {
    if (at>=x.size) return false;
    d.assign((size_t)std::min<uint64_t>(most,x.size-at),'\0');
    std::ifstream s(dir_/f,std::ios::binary);
    r=x; o=w;
    return s.seekg((std::streamoff)at)&&s.read(&d[0],(std::streamsize)d.size());
  }
  return false;
}
bool works::tick(int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  bool ch=false; std::error_code e;
  for (auto&w:v_) if (!w.ended&&!w.open(now)) {w.ended=w.due; ch=true;}
  for (auto i=up_.begin();i!=up_.end();) if (now-i->second.last>120000) {fs::remove(dir_/i->second.x.f,e); i=up_.erase(i);} else ++i;
  if (ch) save();
  return ch;
}
