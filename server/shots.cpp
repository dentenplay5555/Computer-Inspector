#include "shots.hpp"

bool shots::start(const std::string&id,const std::string&by,bool tell,const std::vector<std::string>&ids,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  if (v_.size()>=MAX_JOBS) return false;
  job&j=v_[id]; j.id=id; j.by=by; j.tell=tell; j.seen=now;
  for (auto&x:ids) j.pcs[x];
  return true;
}
std::vector<shots::want> shots::next(int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  std::vector<want> r;
  for (auto i=v_.begin();i!=v_.end();) if (now-i->second.seen>LEFT_MS) i=v_.erase(i); else ++i;
  for (auto&[id,j]:v_) {
    size_t asked=0,ready=0;
    for (auto&[pc,p]:j.pcs) {
      if (p.st==ASKED&&now-p.at>ANSWER_MS) {p.st=FAILED; p.why="no answer";}
      asked+=p.st==ASKED; ready+=p.st==READY;
    }
    for (auto&[pc,p]:j.pcs) {
      if (asked>=AT_ONCE||asked+ready>=HELD) break;
      if (p.st==WAIT) {p.st=ASKED; p.at=now; p.n=++n_; asked++; r.push_back({p.n,pc,j.tell});}
    }
  }
  return r;
}
bool shots::came(uint64_t n,const std::string&pc,std::string jpg,const std::string&why,int64_t now) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&[id,j]:v_) {
    auto i=j.pcs.find(pc);
    if (i==j.pcs.end()||i->second.n!=n||i->second.st!=ASKED) continue;      // only what was asked for
    pic&p=i->second; p.at=now;
    if (jpg.empty()) {p.st=FAILED; p.why=why.empty()?"failed":why;} else {p.st=READY; p.jpg=std::move(jpg);}
    return true;
  }
  return false;
}
void shots::gone(const std::string&pc) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto&[id,j]:v_) if (auto i=j.pcs.find(pc);i!=j.pcs.end()&&i->second.st==ASKED) {i->second.st=FAILED; i->second.why="offline";}
}
bool shots::get(const std::string&id,const std::string&by,const std::vector<std::string>&taken,int64_t now,job&o) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=v_.find(id);
  if (i==v_.end()||i->second.by!=by) return false;
  job&j=i->second; j.seen=now;
  for (auto&pc:taken) if (auto p=j.pcs.find(pc);p!=j.pcs.end()&&p->second.st==READY) {p->second.st=TAKEN; std::string().swap(p->second.jpg);}
  o.id=j.id; o.by=j.by; o.tell=j.tell; o.pcs.clear();
  for (auto&[pc,p]:j.pcs) {pic&q=o.pcs[pc]; q.st=p.st; q.why=p.why; q.at=p.at;}
  return true;
}
bool shots::read(const std::string&id,const std::string&by,const std::string&pc,std::string&jpg) {
  std::lock_guard<std::mutex> l(mu_);
  auto i=v_.find(id);
  if (i==v_.end()||i->second.by!=by) return false;
  auto p=i->second.pcs.find(pc);
  if (p==i->second.pcs.end()||p->second.st!=READY) return false;
  jpg=p->second.jpg; return true;
}
void shots::end(const std::string&id,const std::string&by) {std::lock_guard<std::mutex> l(mu_); auto i=v_.find(id); if (i!=v_.end()&&i->second.by==by) v_.erase(i);}
