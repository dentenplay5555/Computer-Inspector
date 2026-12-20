#include "outbox.hpp"
#include "common/file_proto.hpp"
#include "common/keys.hpp"
#include <mbedtls/sha256.h>
#include <algorithm>
#include <fstream>
namespace fs=std::filesystem;

struct outbox::sum {
  mbedtls_sha256_context c;
  sum() {mbedtls_sha256_init(&c); mbedtls_sha256_starts(&c,0);}
  ~sum() {mbedtls_sha256_free(&c);}
  void add(const std::string&d) {mbedtls_sha256_update(&c,(const unsigned char*)d.data(),d.size());}
  std::string end() {
    unsigned char h[32]; mbedtls_sha256_finish(&c,h);
    std::string s; for (unsigned char b:h) {s+="0123456789abcdef"[b>>4]; s+="0123456789abcdef"[b&15];}
    return s;
  }
};
outbox::outbox()=default;
outbox::~outbox() {
  std::error_code e;
  for (auto&f:v_) if (!f.over) fs::remove(path(f.id),e);
}
void outbox::open(const fs::path&dir) {
  std::lock_guard<std::mutex> l(mu_);
  std::error_code e;
  dir_=dir;
  fs::create_directories(dir_,e);
  fs::permissions(dir_,fs::perms::owner_all,e);
  // only what this made: names of 16 characters 0-9a-f
  for (auto&x:fs::directory_iterator(dir_,e)) {
    const std::string n=x.path().filename().string();
    std::error_code e2;
    if (n.size()==fp::FID&&n.find_first_not_of("0123456789abcdef")==std::string::npos&&x.is_regular_file(e2)) fs::remove(x.path(),e2);
  }
}
void outbox::drop(file&f) {
  f.over=true; f.ready=false;
  sums_.erase(f.id);
  std::error_code e; fs::remove(path(f.id),e);
}

std::string outbox::make(const std::string&by,const std::string&name,uint64_t size,const std::string&who,const std::vector<std::string>&ids,int64_t now,std::string&id,const std::string&dir,bool full) {
  file f;
  f.name=fp::safe_name(name);
  if (f.name.empty()) return "name";
  if (size>fp::MAX_FILE) return "size";
  if (ids.empty()) return "no computers";
  f.dir=dir; f.full=full; f.by=by; f.who=who; f.size=size; f.made=f.last=now;
  for (auto&x:ids) f.to[x];
  std::lock_guard<std::mutex> l(mu_);
  size_t active=0; uint64_t all=size,missing=size;
  for (auto&x:v_) if (!x.over) {active++; all+=x.size; missing+=x.size-x.have;}
  if (active>=MAX_ACTIVE||all>MAX_ALL) return "too many";
  std::error_code e;
  const auto sp=fs::space(dir_,e);
  if (!e&&sp.available<missing+512ull*1024*1024) return "disk";
  f.id=rand_hex(fp::FID/2);
  if (f.id.empty()) return "disk";
  if (!std::ofstream(path(f.id),std::ios::binary)) return "disk";
  auto s=std::make_unique<sum>();
  if (!size) {f.sha=s->end(); f.ready=true;} else sums_[f.id]=std::move(s);
  id=f.id;
  v_.push_back(std::move(f));
  for (size_t i=0;v_.size()>200&&i<v_.size();) if (v_[i].over) v_.erase(v_.begin()+(long)i); else i++;
  return "";
}
std::string outbox::data(const std::string&id,const std::string&by,uint64_t at,const std::string&d,int64_t now,uint64_t&have,bool&ready) {
  std::lock_guard<std::mutex> l(mu_);
  ready=false; have=0;
  auto f=std::find_if(v_.begin(),v_.end(),[&](const file&x){return x.id==id&&x.by==by&&!x.over;});
  if (f==v_.end()) return "unknown";
  have=f->have;
  if (f->ready||at!=f->have) return "at";
  if (d.empty()||d.size()>f->size-f->have) return "size";
  {
    std::ofstream o(path(id),std::ios::binary|std::ios::app);
    if (!o.write(d.data(),(std::streamsize)d.size())||!o.flush()) {drop(*f); return "disk";}
  }
  sums_[id]->add(d);
  have=f->have+=d.size(); f->last=now;
  if (f->have==f->size) {f->sha=sums_[id]->end(); sums_.erase(id); f->ready=ready=true;}
  return "";
}
bool outbox::cancel(const std::string&id,const std::string&by,bool any,file&f) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&x:v_) if (x.id==id&&!x.over&&(any||x.by==by)) {x.off=true; drop(x); f=x; return true;}
  return false;
}
std::vector<outbox::file> outbox::list() const {
  std::lock_guard<std::mutex> l(mu_);
  return {v_.rbegin(),v_.rend()};
}
std::vector<outbox::offer> outbox::offers(const std::string&pc,bool full) const {
  std::lock_guard<std::mutex> l(mu_);
  std::vector<offer> o;
  for (auto&x:v_) if (x.ready&&x.full==full) {auto t=x.to.find(pc); if (t!=x.to.end()&&!t->second.st) o.push_back({x.id,x.name,x.sha,x.size,x.dir});}
  return o;
}
std::string outbox::piece(const std::string&pc,bool full,const std::string&id,uint64_t at,int64_t now) {
  uint64_t n=0;
  {
    std::lock_guard<std::mutex> l(mu_);
    auto f=std::find_if(v_.begin(),v_.end(),[&](const file&x){return x.id==id&&x.ready&&x.full==full;});
    if (f==v_.end()) return "";
    auto t=f->to.find(pc);
    if (t==f->to.end()||t->second.st||at>=f->size) return "";
    t->second.at=at; t->second.last=now;
    n=std::min<uint64_t>(fp::PIECE,f->size-at);
  }
  std::ifstream i(path(id),std::ios::binary);
  std::string d((size_t)n,'\0');
  if (!i.seekg((std::streamoff)at)||!i.read(&d[0],(std::streamsize)n)) return "";
  return fp::pack(id,at,d);
}
bool outbox::ended(const std::string&pc,bool full,const std::string&id,const std::string&why,file&f) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&x:v_) if (x.id==id&&x.ready&&x.full==full) {
    auto t=x.to.find(pc);
    if (t==x.to.end()||t->second.st) return false;
    t->second.st=why.empty()?1:2; t->second.why=why;
    if (std::any_of(x.to.begin(),x.to.end(),[](const auto&y){return !y.second.st;})) return false;
    drop(x); f=x;
    return true;
  }
  return false;
}
std::vector<outbox::file> outbox::tick(int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  std::vector<file> gone;
  for (auto&x:v_) if (!x.over&&(now-x.made>KEEP_MS||(!x.ready&&now-x.last>2*60*1000))) {   // the second: the browser went away
    for (auto&[p,t]:x.to) if (!t.st) {t.st=2; t.why=x.ready?"not online for a day":"upload stopped";}
    drop(x); gone.push_back(x);
  }
  v_.erase(std::remove_if(v_.begin(),v_.end(),[&](const file&x){return x.over&&now-x.made>KEEP_MS+60*60*1000;}),v_.end());
  return gone;
}
