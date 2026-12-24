#include "shells.hpp"
#include "common/helper_proto.hpp"
#include "common/safe.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>
#include <vector>
using json=nlohmann::json;

namespace {
constexpr size_t KEEP=1024*1024;             // of what one printed
constexpr size_t OVER=10;                    // that ended and can still be read
constexpr int64_t DAY=86400000;
std::atomic<int> threads{0};
int64_t now_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
std::string dump(const json&j) {return j.dump(-1,' ',false,json::error_handler_t::replace);}
std::string str(const json&m,const char*k) {return m.contains(k)&&m[k].is_string()?m[k].get<std::string>():"";}
int in(int v,int a,int b) {return std::min(std::max(v,a),b);}
const std::string ALT="\x1b[?1049h",BACK="\x1b[?1049l";
}
struct Shells::shell {
  std::string id,account,by; bool keep=true; int64_t at=0;      // these never change
  std::mutex m; std::condition_variable cv;  // guards the rest
  std::shared_ptr<Term> t; std::string name,why,log,view;
  uint64_t base=0,pos=0,sent=0,seen=0;       // log starts at base; the view has it up to pos
  int cols=80,rows=24; int64_t left=0,ended=0;
  bool over=false,gone=false,alt=false,fresh=false;     // alt: a program has the whole screen. fresh: a view has just come
  uint64_t end() const {return base+log.size();}
};
Shells::ptr Shells::by_id(const std::string&s) {std::lock_guard<std::mutex> l(mu_); auto i=all_.find(s); return i==all_.end()?nullptr:i->second;}
Shells::ptr Shells::by_view(const std::string&v) {
  if (v.empty()) return nullptr;
  std::lock_guard<std::mutex> l(mu_);
  for (auto&[k,s]:all_) {std::lock_guard<std::mutex> l2(s->m); if (s->view==v) return s;}
  return nullptr;
}
void Shells::drop(const ptr&s) {
  {std::lock_guard<std::mutex> l(mu_); all_.erase(s->id);}
  {std::lock_guard<std::mutex> l(s->m); s->gone=true;}
  s->cv.notify_all();
}

void Shells::reader(ptr s) {
  std::shared_ptr<Term> t; {std::lock_guard<std::mutex> l(s->m); t=s->t;}
  std::vector<char> b(16384); std::string tail;
  while (size_t n=t->read(b.data(),b.size())) {
    std::unique_lock<std::mutex> l(s->m);
    // one who looks but is slow holds the program up, as a real terminal does
    s->cv.wait(l,[&]{return s->over||s->gone||s->view.empty()||s->end()-s->pos<hp::WINDOW;});
    s->log.append(b.data(),n);
    tail.append(b.data(),n);
    const size_t a=tail.rfind(ALT),c=tail.rfind(BACK);
    if (a!=std::string::npos||c!=std::string::npos) s->alt=a!=std::string::npos&&(c==std::string::npos||a>c);
    if (tail.size()>ALT.size()-1) tail.erase(0,tail.size()-(ALT.size()-1));
    if (s->log.size()>KEEP+KEEP/4) {const size_t cut=s->log.size()-KEEP; s->log.erase(0,cut); s->base+=cut; s->pos=std::max(s->pos,s->base);}
    l.unlock(); s->cv.notify_all();
  }
  t->end();
  {std::lock_guard<std::mutex> l(s->m); s->over=true; s->ended=now_ms(); s->t.reset();}
  s->cv.notify_all();
  t.reset();                                 // waits for the process
  bool keep; {std::lock_guard<std::mutex> l(s->m); keep=s->keep||!s->view.empty();}
  if (!keep) drop(s);
}
void Shells::sender(ptr s) {
  std::unique_lock<std::mutex> l(s->m);
  while (true) {
    s->cv.wait(l,[&]{return s->gone||(!s->view.empty()&&(s->fresh||(s->pos<s->end()?s->sent-s->seen<hp::WINDOW:s->over)));});
    if (s->gone) return;
    const std::string v=s->view;
    if (s->fresh) {
      // a program with the whole screen draws it again when the size changes
      s->fresh=false;
      if (auto t=s->t;t&&s->alt) {
        const int c=s->cols,r=s->rows; l.unlock();
        t->size(c,r>5?r-1:r+1); std::this_thread::sleep_for(std::chrono::milliseconds(80)); t->size(c,r);
        l.lock();
      }
      continue;
    }
    if (s->pos<s->end()) {
      const std::string d=s->log.substr((size_t)(s->pos-s->base),16384);
      s->pos+=d.size(); s->sent+=d.size();
      l.unlock(); s->cv.notify_all();
      bin_(hp::pack(v,d.data(),d.size()));
      l.lock();
      continue;
    }
    const std::string why=s->why; s->view.clear(); const bool keep=s->keep; l.unlock();
    say_(dump({{"type","term_end"},{"t",v},{"why",why}}));
    if (!keep) drop(s);
    l.lock();
  }
}

void Shells::open(const std::string&view,const std::string&account,int cols,int rows,const std::string&by,bool keep) {
  auto no=[&](const std::string&why){say_(dump({{"type","term_end"},{"t",view},{"why",why}}));};
  if (view.size()!=hp::SID||by_id(view)||by_view(view)) return;
  int on=0; {std::lock_guard<std::mutex> l(mu_); for (auto&[k,s]:all_) {std::lock_guard<std::mutex> l2(s->m); on+=!s->over;}}
  if (on>=hp::MAX_PC) return no("too many terminals on this computer");
  std::string why; auto s=std::make_shared<shell>();
  s->cols=in(cols,10,500); s->rows=in(rows,4,200);
  s->t=term_open(account,s->cols,s->rows,why);
  if (!s->t) return no(why);
  s->id=view; s->account=account; s->by=by; s->keep=keep; s->at=now_ms(); s->view=view;
  {std::lock_guard<std::mutex> l(mu_); all_[s->id]=s;}
  say_(dump({{"type","term_on"},{"t",view},{"s",s->id},{"replay",0}}));
  threads+=2;
  std::thread([this,s]{safe("A terminal",[&]{reader(s);}); threads--;}).detach();
  std::thread([this,s]{safe("A terminal",[&]{sender(s);}); threads--;}).detach();
}
void Shells::attach(const std::string&view,const std::string&id,const std::string&by,int cols,int rows) {
  const ptr s=by_id(id);
  auto no=[&](const char*why){say_(dump({{"type","term_end"},{"t",view},{"why",why}}));};
  if (view.size()!=hp::SID||by_view(view)) return;
  if (!s) return no("unknown terminal");
  if (s->by!=by) return no("opened by someone else");
  std::string old;
  {
    std::lock_guard<std::mutex> l(s->m);
    if (s->gone) return no("unknown terminal");
    old=s->view;
    // from the start of a line, when the beginning is not there any more
    size_t from=0;
    if (s->base) {const size_t nl=s->log.find('\n'); from=nl==std::string::npos?0:nl+1;}
    s->pos=s->base+from; s->sent=s->seen=0; s->view=view; s->left=0; s->fresh=true;
    s->cols=in(cols,10,500); s->rows=in(rows,4,200);
    say_(dump({{"type","term_on"},{"t",view},{"s",id},{"replay",s->log.size()-from},{"alt",s->alt&&s->log.find(ALT,from)==std::string::npos},{"over",s->over}}));
    if (s->t) s->t->size(s->cols,s->rows);
  }
  s->cv.notify_all();
  if (!old.empty()) say_(dump({{"type","term_end"},{"t",old},{"why","opened in another window"}}));
}
void Shells::leave(const std::string&view,bool end) {
  const ptr s=by_view(view); if (!s) return;
  std::shared_ptr<Term> t; bool over;
  {std::lock_guard<std::mutex> l(s->m); s->view.clear(); s->left=now_ms(); over=s->over; if (end||!s->keep) {s->keep=false; t=s->t;}}
  s->cv.notify_all();
  if (t) t->end(); else if (over&&end) drop(s);
}
void Shells::type(const std::string&view,const std::string&d) {
  const ptr s=by_view(view); if (!s) return;
  std::shared_ptr<Term> t; {std::lock_guard<std::mutex> l(s->m); t=s->t;}
  if (t) t->write(d);
}
void Shells::size(const std::string&view,int cols,int rows) {
  const ptr s=by_view(view); if (!s) return;
  std::lock_guard<std::mutex> l(s->m);
  s->cols=in(cols,10,500); s->rows=in(rows,4,200);
  if (s->t) s->t->size(s->cols,s->rows);
}
void Shells::ack(const std::string&view,uint64_t n) {
  const ptr s=by_view(view); if (!s) return;
  {std::lock_guard<std::mutex> l(s->m); s->seen=std::min(s->sent,s->seen+n);}
  s->cv.notify_all();
}
void Shells::lost() {
  std::vector<std::string> v;
  {std::lock_guard<std::mutex> l(mu_); for (auto&[k,s]:all_) {std::lock_guard<std::mutex> l2(s->m); if (!s->view.empty()) v.push_back(s->view);}}
  for (auto&x:v) leave(x,false);
}
void Shells::stop() {
  std::vector<ptr> v;
  {std::lock_guard<std::mutex> l(mu_); for (auto&[k,s]:all_) v.push_back(s); all_.clear();}
  for (auto&s:v) {
    std::shared_ptr<Term> t;
    {std::lock_guard<std::mutex> l(s->m); s->gone=true; t=s->t;}
    s->cv.notify_all();
    if (t) t->end();
  }
  for (int i=0;i<50&&threads;i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}
void Shells::tick() {
  const int64_t now=now_ms();
  std::vector<std::pair<int64_t,ptr>> over; std::vector<std::shared_ptr<Term>> old;
  {
    std::lock_guard<std::mutex> l(mu_);
    for (auto&[k,s]:all_) {
      std::lock_guard<std::mutex> l2(s->m);
      if (s->over) {if (s->view.empty()) over.push_back({s->ended,s});}
      else if (s->view.empty()&&s->left&&now-s->left>7*DAY) {s->why="nobody came back for 7 days"; old.push_back(s->t);}
    }
  }
  for (auto&t:old) if (t) t->end();
  std::sort(over.begin(),over.end(),[](auto&a,auto&b){return a.first>b.first;});
  for (size_t i=0;i<over.size();i++) if (i>=OVER||now-over[i].first>DAY) drop(over[i].second);
}
json Shells::op(const std::string&op,const json&m) {
  auto no=[](const char*w){return json{{"ok",false},{"why",w}};};
  if (op=="terms") {
    std::vector<ptr> v; {std::lock_guard<std::mutex> l(mu_); for (auto&[k,s]:all_) v.push_back(s);}
    std::sort(v.begin(),v.end(),[](const ptr&a,const ptr&b){return a->at<b->at;});
    json a=json::array();
    for (auto&s:v) {
      std::lock_guard<std::mutex> l(s->m);
      a.push_back({{"s",s->id},{"name",s->name},{"account",s->account},{"by",s->by},{"at",s->at},{"over",s->over},{"ended",s->ended},{"seen",!s->view.empty()},{"left",s->left},{"why",s->why}});
    }
    return {{"ok",true},{"list",a}};
  }
  const ptr s=by_id(str(m,"s"));
  if (!s) return no("unknown terminal");
  if (op=="term_kill") {                     // any administrator may, as long as it is not to look at it
    std::shared_ptr<Term> t; {std::lock_guard<std::mutex> l(s->m); t=s->t; if (t) s->why="ended by "+str(m,"by");}
    std::cout<<"Terminal of "<<s->by<<" as "<<s->account<<" ended by "<<str(m,"by")<<std::endl;
    if (!t) {drop(s); return {{"ok",true}};}
    t->end(); t.reset();
    for (int i=0;i<50;i++) {{std::lock_guard<std::mutex> l(s->m); if (s->over) break;} std::this_thread::sleep_for(std::chrono::milliseconds(100));}
    return {{"ok",true}};
  }
  if (s->by!=str(m,"by")) return no("opened by someone else");
  std::lock_guard<std::mutex> l(s->m);
  if (op=="term_name") {s->name=str(m,"name").substr(0,200); return {{"ok",true}};}
  if (op=="term_log") return {{"ok",true},{"log",s->log},{"cut",s->base>0}};
  return no("unknown action");
}
