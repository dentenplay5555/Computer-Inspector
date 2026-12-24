#include "poll.hpp"
#include "agent/json.hpp"
#include <algorithm>
#include <fstream>
namespace fs=std::filesystem;
using json=nlohmann::json;

std::vector<int> question::sums() const {
  std::vector<int> n(opts.size(),0);
  for (auto&[pc,i]:votes) if (i>=0&&(size_t)i<n.size()) n[(size_t)i]++;
  return n;
}
void polls::open(const fs::path&file) {
  std::lock_guard<std::mutex> l(mu_);
  file_=file; v_.clear();
  std::ifstream f(file_,std::ios::binary);
  const json j=f?json::parse(f,nullptr,false):json();
  if (!j.is_array()) return;
  for (auto&x:j) {
    try {
      question p;
      p.id=x.at("id").get<std::string>(); p.q=x.at("q").get<std::string>(); p.opts=x.at("opts").get<std::vector<std::string>>();
      p.kind=x.at("kind").get<std::string>(); p.target=x.at("target").get<std::string>(); p.to=x.at("to").get<std::string>(); p.by=x.at("by").get<std::string>();
      p.at=x.at("at").get<int64_t>(); p.ended=x.at("ended").get<int64_t>(); p.show=x.at("show").get<bool>();
      p.votes=x.at("votes").get<std::map<std::string,int>>();
      if (p.opts.size()>=MIN&&p.opts.size()<=MOST&&v_.size()<KEEP) v_.push_back(p);
    } catch (const json::exception&) {}      // a damaged one is left out
  }
}
void polls::save() {
  json a=json::array();
  for (auto&p:v_) a.push_back({{"id",p.id},{"q",p.q},{"opts",p.opts},{"kind",p.kind},{"target",p.target},{"to",p.to},{"by",p.by},{"at",p.at},{"ended",p.ended},{"show",p.show},{"votes",p.votes}});
  fs::path tmp=file_; tmp+=".tmp";
  {
    std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
    f<<a.dump(-1,' ',false,json::error_handler_t::replace);
    if (!f.flush()) return;
  }
  std::error_code e;
  fs::permissions(tmp,fs::perms::owner_read|fs::perms::owner_write,e);
  fs::rename(tmp,file_,e);                   // whole or not at all
}
std::vector<question> polls::list() const {std::lock_guard<std::mutex> l(mu_); return {v_.begin(),v_.end()};}
bool polls::last(question&p) const {
  std::lock_guard<std::mutex> l(mu_);
  if (v_.empty()) return false;
  p=v_.front(); return true;
}
std::string polls::start(question p) {
  std::lock_guard<std::mutex> l(mu_);
  if (!v_.empty()&&!v_.front().ended) return "open";
  v_.push_front(std::move(p));
  while (v_.size()>KEEP) v_.pop_back();
  save(); return "";
}
bool polls::end(const std::string&id,int64_t now,question&p) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&x:v_) if (x.id==id&&!x.ended) {x.ended=now; p=x; save(); return true;}
  return false;
}
bool polls::drop(const std::string&id,question&p) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=std::find_if(v_.begin(),v_.end(),[&](const question&x){return x.id==id;});
  if (i==v_.end()) return false;
  p=*i; v_.erase(i); save(); return true;
}
std::string polls::vote(const std::string&id,const std::string&pc,int i) {
  std::lock_guard<std::mutex> l(mu_);
  if (v_.empty()||v_.front().id!=id||v_.front().ended||i<0||(size_t)i>=v_.front().opts.size()) return "closed";
  v_.front().votes[pc]=i; save(); return "";
}
