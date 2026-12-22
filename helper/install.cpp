#include "install.hpp"
#include "common/safe.hpp"
#include "common/exedir.hpp"
#include "common/file_proto.hpp"
#include <mbedtls/sha256.h>
#include <iostream>
namespace fs=std::filesystem;

struct Installer::sum {
  mbedtls_sha256_context c;
  sum() {mbedtls_sha256_init(&c); mbedtls_sha256_starts(&c,0);}
  ~sum() {mbedtls_sha256_free(&c);}
};
bool sw_name_ok(const std::string&s) {
  if (s.empty()||s.size()>120||!std::isalnum((unsigned char)s[0])) return false;
  for (unsigned char c:s) if (!std::isalnum(c)&&std::string("+._:@/-").find((char)c)==std::string::npos) return false;
  return true;
}
std::string sw_tail(std::string s) {
  std::string o; for (char c:s) if (c=='\n'||(unsigned char)c>=32) o+=c;
  while (!o.empty()&&(o.back()=='\n'||o.back()==' ')) o.pop_back();
  if (o.size()>400) {size_t a=o.size()-400; while (a<o.size()&&((unsigned char)o[a]&0xC0)==0x80) a++; o=o.substr(a);}
  return o;
}
Installer::Installer(std::function<void(const std::string&,uint64_t)> get,std::function<void(const std::string&,const std::string&,const std::string&)> done)
  :get_(std::move(get)),done_(std::move(done)),dir_(fs::u8path(exe_dir())/"software") {clean();}
Installer::~Installer() {
  stop_=true;                                // an installer that runs goes on by itself
  if (th_.joinable()) th_.join();
  clean();
}
// beside the helper: students cannot change anything there
void Installer::clean() {std::error_code e; fs::remove_all(dir_,e);}
void Installer::end(const std::string&why,const std::string&note) {
  on_=runs_=false; out_.close(); sum_.reset(); clean();
  if (was_.size()>50) was_.clear();
  was_[o_.job]={why,note};
  std::cout<<(o_.op=="remove"?"Removing ":"Installing ")<<(o_.kind=="file"?o_.file:o_.what)<<": "<<(why.empty()?"done":why)<<std::endl;
  done_(o_.job,why,note);
}
void Installer::order(const sw_order&o) {
  std::lock_guard<std::mutex> l(mu_);
  if (auto i=was_.find(o.job);i!=was_.end()) return done_(o.job,i->second.first,i->second.second);
  if (on_) {
    if (o.job==o_.job&&!runs_) get_(o_.job,at_);         // the piece may have been lost
    return;                                              // the server asks again
  }
  if (th_.joinable()) th_.join();
  o_=o; on_=true; at_=0;
  if (o.op!="install"&&o.op!="remove") return end("unknown action","");
  if (o.kind!="file") return go();
  const std::string name=fp::safe_name(o.file);
  if (!o.size||o.size>fp::MAX_FILE||name.empty()) return end("bad file","");
  std::error_code e; clean(); fs::create_directories(dir_,e);
  if (!e) fs::permissions(dir_,fs::perms::owner_all,e);
  const auto sp=fs::space(dir_,e);
  if (e) return end("the folder of the helper cannot be written","");
  if (sp.available<o.size*2+256ull*1024*1024) return end("not enough disk space","");
  path_=dir_/fs::u8path(name);
  out_.open(path_,std::ios::binary|std::ios::trunc);
  if (!out_) return end("the folder of the helper cannot be written","");
  sum_=std::make_unique<sum>();
  get_(o_.job,0);
}
void Installer::piece(const std::string&b) {
  std::lock_guard<std::mutex> l(mu_);
  if (!on_||runs_||b.size()<10||!sum_) return;
  uint64_t at=0; for (int i=1;i<9;i++) at=at<<8|(unsigned char)b[i];
  const size_t n=b.size()-9;
  if (at!=at_||n>o_.size-at_) return;
  mbedtls_sha256_update(&sum_->c,(const unsigned char*)b.data()+9,n);
  if (!out_.write(b.data()+9,(std::streamsize)n)) return end("not enough disk space","");
  at_+=n;
  if (at_<o_.size) return get_(o_.job,at_);
  out_.close();
  unsigned char h[32]; mbedtls_sha256_finish(&sum_->c,h);
  std::string s; for (unsigned char c:h) {s+="0123456789abcdef"[c>>4]; s+="0123456789abcdef"[c&15];}
  if (!out_||s!=o_.sha) return end("the file arrived damaged","");
  go();
}
void Installer::go() {
  runs_=true;
  const sw_order o=o_; const fs::path p=path_;
  th_=std::thread([this,o,p]{
    std::string note,why="failed"; safe("Installing",[&]{why=sw_do(o,p,stop_,note);});
    std::lock_guard<std::mutex> l(mu_);
    if (!stop_) end(why,note);               // stopped: the server asks the next helper again
  });
}
