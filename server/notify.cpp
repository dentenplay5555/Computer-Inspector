#include "notify.hpp"
#include "common/keys.hpp"
#include "common/safe.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mbedtls/base64.h>
using json=nlohmann::json; namespace fs=std::filesystem;
namespace {
int64_t clock_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
std::string str(const json&j,const char*k) {return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():"";}
bool write(const fs::path&p,const json&j) {
  fs::path t=p; t+=".tmp"; std::error_code e;
  {std::ofstream f(t,std::ios::binary|std::ios::trunc); fs::permissions(t,fs::perms::owner_read|fs::perms::owner_write,e); f<<j.dump(-1,' ',false,json::error_handler_t::replace); if (!f.flush()) return false;}
  fs::rename(t,p,e); return !e;
}
json read(const fs::path&p) {std::ifstream f(p,std::ios::binary); return f?json::parse(f,nullptr,false):json();}
std::tm local(int64_t ms) {
  const time_t t=(time_t)(ms/1000); std::tm r{};
#ifdef _WIN32
  localtime_s(&r,&t);
#else
  localtime_r(&t,&r);
#endif
  return r;
}
std::string when(int64_t ms,const char*f) {const std::tm t=local(ms); char b[64]; return std::string(b,strftime(b,sizeof b,f,&t));}
std::string b64(const std::string&s) {
  size_t n=0; mbedtls_base64_encode(nullptr,0,&n,(const unsigned char*)s.data(),s.size()); std::string o(n,0);
  mbedtls_base64_encode((unsigned char*)&o[0],n,&n,(const unsigned char*)s.data(),s.size()); o.resize(n); return o;
}
// at most n bytes, and no half letter at the end
std::string cut(const std::string&s,size_t n) {if (s.size()<=n) return s; while (n&&((unsigned char)s[n]&0xc0)==0x80) n--; return s.substr(0,n)+"…";}
const std::map<std::string,std::pair<const char*,const char*>> KIND={
  {"service_down",{"บริการไม่ทำงาน","Service not working"}},{"group_offline",{"หลายเครื่องออฟไลน์พร้อมกัน กลุ่ม","Several computers went offline together, group"}},
  {"group_net",{"ทราฟฟิกสูงพร้อมกัน กลุ่ม","High traffic on several computers, group"}},{"group_load",{"ภาระงานสูงพร้อมกัน กลุ่ม","High load on several computers, group"}},
  {"pc_crit",{"เครื่องอยู่ในสถานะวิกฤตนานกว่า 5 นาที","Computer critical for more than 5 minutes"}},{"own",{"เหตุการณ์ที่บันทึกโดยเจ้าหน้าที่","Incident written down by staff"}},{"test",{"ข้อความทดสอบ","Test message"}}};
const std::map<std::string,int> LEVEL={{"service_down",3},{"group_offline",3},{"group_net",2},{"group_load",2},{"pc_crit",2},{"own",1}};
const char*LV[2][4]={{"","ข้อมูล","เตือน","วิกฤต"},{"","Information","Warning","Critical"}};
std::string lvl_id(int l) {return l==3?"critical":l==2?"warning":"info";}
bool addr_ok(const std::string&s) {
  const size_t a=s.find('@'); if (a==std::string::npos||!a||a+1>=s.size()||s.size()>254||s.find('@',a+1)!=std::string::npos||!outnet::host_ok(s.substr(a+1))) return false;
  for (unsigned char c:s) if (c<=0x20||c>=0x7f||std::strchr("<>()[],;:\\\"",c)) return false;
  return true;
}
std::vector<std::string> list_of(const std::string&s) {
  std::vector<std::string> v; std::string x; for (char c:s+",") if (c==','||c==';'||c==' '||c=='\n') {if (!x.empty()) v.push_back(x); x.clear();} else x+=c; return v;
}
// ---- mail. a password never goes out without encryption
struct smtp {
  outnet::line l{20000}; std::string in,said;
  int code() {                                              // the next answer; 0: none
    said.clear();
    while (true) {
      const size_t e=in.find("\r\n");
      if (e==std::string::npos) {if (in.size()>65536||!l.get(in)) return 0; continue;}
      const std::string x=in.substr(0,e); in.erase(0,e+2); if (x.size()<3) return 0;
      said+=x.size()>4?x.substr(4)+"\n":""; if (x.size()==3||x[3]!='-') return std::atoi(x.c_str());
    }
  }
  int cmd(const std::string&s) {return l.put(s+"\r\n")?code():0;}
};
notifier::sent mail(const std::map<std::string,std::string>&set,const std::string&title,const std::string&text,int64_t now) {
  auto g=[&](const char*k){auto i=set.find(k); return i==set.end()?std::string():i->second;};
  notifier::sent r; smtp s; const std::string host=g("host"),mode=g("tls"),user=g("user"); outnet::trust t; t.fp=g("fp");
  auto fail=[&](int c,const std::string&at){
    r.why=c?at+": "+std::to_string(c)+" "+cut(s.said.substr(0,s.said.find('\n')),150):s.l.why().empty()?"closed":s.l.why();
    r.again=c?c<500:r.why.rfind("certificate",0)!=0; if (r.why.rfind("certificate",0)==0) r.fp=s.l.fp(); return r;
  };
  if (!s.l.open(host,std::atoi(g("port").c_str()))||(mode=="tls"&&!s.l.tls(host,t))) return fail(0,"");
  int c=s.code(); if (c!=220) return fail(c,"connect");
  if ((c=s.cmd("EHLO computer-inspector.local"))!=250) return fail(c,"EHLO");
  if (mode=="starttls") {
    if (s.said.find("STARTTLS")==std::string::npos) {r.why="no encryption offered"; return r;}
    if ((c=s.cmd("STARTTLS"))!=220) return fail(c,"STARTTLS");
    if (!s.in.empty()) {r.why="bad answer"; return r;}      // sent before the encryption: not theirs, perhaps
    if (!s.l.tls(host,t)) return fail(0,"");
    if ((c=s.cmd("EHLO computer-inspector.local"))!=250) return fail(c,"EHLO");
  }
  if (!user.empty()) {
    if (!s.l.secure()) {r.why="no encryption"; return r;}
    const std::string pw=g("pass");
    if (s.said.find("PLAIN")!=std::string::npos||s.said.find("LOGIN")==std::string::npos) c=s.cmd("AUTH PLAIN "+b64(std::string(1,'\0')+user+std::string(1,'\0')+pw));
    else if ((c=s.cmd("AUTH LOGIN"))==334&&(c=s.cmd(b64(user)))==334) c=s.cmd(b64(pw));
    if (c!=235) return fail(c,"sign-in");
  }
  if ((c=s.cmd("MAIL FROM:<"+g("from")+">"))!=250) return fail(c,"sender");
  std::string to; int got=0,bad=0; std::string why;
  for (auto&a:list_of(g("to"))) {if ((c=s.cmd("RCPT TO:<"+a+">"))==250||c==251) {got++; to+=(to.empty()?"":", ")+a;} else {if (!c) return fail(0,""); bad=c; why=s.said;}}
  if (!got) {s.said=why; return fail(bad,"recipient");}
  if ((c=s.cmd("DATA"))!=354) return fail(c,"DATA");
  char d[64]; const time_t tt=(time_t)(now/1000); std::tm u{};
#ifdef _WIN32
  gmtime_s(&u,&tt);
#else
  gmtime_r(&tt,&u);
#endif
  static const char*W[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"},*M[]={"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
  snprintf(d,sizeof d,"%s, %02d %s %d %02d:%02d:%02d +0000",W[u.tm_wday],u.tm_mday,M[u.tm_mon],1900+u.tm_year,u.tm_hour,u.tm_min,u.tm_sec);
  // the subject in pieces of whole letters, 45 bytes at most each
  std::string sub; for (size_t i=0;i<title.size();) {size_t n=std::min<size_t>(45,title.size()-i); while (i+n<title.size()&&((unsigned char)title[i+n]&0xc0)==0x80) n--; sub+=(sub.empty()?"":"\r\n ")+std::string("=?UTF-8?B?")+b64(title.substr(i,n))+"?="; i+=n;}
  std::string b=b64(text),body; for (size_t i=0;i<b.size();i+=76) body+=b.substr(i,76)+"\r\n";
  const std::string from=g("from");
  if (!s.l.put("From: Computer Inspector <"+from+">\r\nTo: "+to+"\r\nSubject: "+sub+"\r\nDate: "+d+"\r\nMessage-ID: <"+rand_hex(16)+from.substr(from.find('@'))+">\r\nAuto-Submitted: auto-generated\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n"+body+".\r\n")) return fail(0,"");
  if ((c=s.code())!=250) return fail(c,"message");
  s.l.put("QUIT\r\n"); r.ok=true; if (bad) r.why="recipient: "+std::to_string(bad)+" "+cut(why.substr(0,why.find('\n')),150); return r;
}
notifier::sent post(const std::string&url,const std::string&body,const outnet::heads&extra) {
  outnet::heads h=extra; h.push_back({"Content-Type","application/json"});
  const outnet::ans a=outnet::http("POST",url,h,body,20000); notifier::sent r;
  if (!a.why.empty()) {r.why=a.why; r.again=a.why.rfind("certificate",0)!=0; return r;}
  if (a.st>=200&&a.st<300) {r.ok=true; return r;}
  r.why="status "+std::to_string(a.st); r.again=a.st==429||a.st==408||a.st>=500;
  const json j=json::parse(a.body,nullptr,false);
  if (j.is_object()) {
    const std::string s=str(j,j.contains("description")?"description":"message"); if (!s.empty()) r.why+=": "+cut(s,150);
    double w=0; if (j.contains("retry_after")&&j["retry_after"].is_number()) w=j["retry_after"]; else if (j.contains("parameters")&&j["parameters"].is_object()&&j["parameters"].contains("retry_after")&&j["parameters"]["retry_after"].is_number()) w=j["parameters"]["retry_after"];
    r.after=(int)std::min(3600.0,std::max(0.0,w)+(w>0));
  }
  return r;
}
// tests may put a stand-in on this computer in the place of telegram and discord
std::string base(const char*usual) {const char*e=std::getenv("CI_NOTIFY_BASE"); return e&&std::string(e).rfind("http://127.0.0.1:",0)==0?std::string(e):usual;}
}

notifier::~notifier() {{std::lock_guard<std::mutex> l(mu_); end_=true;} cv_.notify_all(); if (th_.joinable()) th_.join();}
int notifier::level_of(const std::string&k) const {if (auto i=lvl_.find(k);i!=lvl_.end()) return i->second; auto d=LEVEL.find(k); return d==LEVEL.end()?2:d->second;}
bool notifier::level(const std::string&k,int l) {
  std::lock_guard<std::mutex> g(mu_); if (!LEVEL.count(k)||l<0||l>3) return false; const int old=level_of(k); lvl_[k]=l; if (save_defs()) return true; lvl_[k]=old; return false;
}
static json ev_out(const notifier::event&e) {return {{"key",e.key},{"kind",e.kind},{"title",e.title},{"text",e.text},{"pcs",e.pcs},{"at",e.at}};}
static notifier::event ev_in(const json&j) {notifier::event e; e.key=j.at("key"); e.kind=j.at("kind"); e.title=j.at("title"); e.text=j.at("text"); e.pcs=j.at("pcs").get<std::vector<std::string>>(); e.at=j.at("at"); return e;}
bool notifier::save_defs() {
  json a=json::array(); for (auto&[k,c]:ch_) a.push_back({{"id",c.id},{"name",c.name},{"kind",c.kind},{"lang",c.lang},{"on",c.on},{"over",c.over},{"wake",c.wake},{"least",c.least},{"remind",c.remind},{"from",c.from},{"to",c.to},{"set",c.set}});
  return write(dir_/"notify.json",{{"channels",a},{"levels",lvl_}});
}
void notifier::save_state() {
  json o=json::array(),q=json::object(),g=json::array();
  for (auto&[k,x]:on_) o.push_back({{"e",ev_out(x.e)},{"lvl",x.lvl},{"taken",x.taken},{"told",x.told}});
  for (auto&[k,x]:li_) {json a=json::array(); for (auto&m:x.q) a.push_back({{"what",m.what},{"e",ev_out(m.e)},{"lvl",m.lvl},{"due",m.due},{"since",m.since}}); q[k]={{"q",a},{"why",x.why},{"ok",x.ok}};}
  for (auto&n:log_) g.push_back({n.at,n.chan,n.title,n.why,n.n,n.ok});
  if (write(dir_/"notify-state.json",{{"open",o},{"wait",q},{"log",g}})) dirty_=false;
}
void notifier::open(const fs::path&dir) {
  std::lock_guard<std::mutex> l(mu_); dir_=dir; const json j=read(dir/"notify.json"),s=read(dir/"notify-state.json");
  if (j.is_object()) {
    if (j.contains("levels")&&j["levels"].is_object()) for (auto&[k,x]:j["levels"].items()) if (LEVEL.count(k)&&x.is_number_integer()) lvl_[k]=std::clamp(x.get<int>(),0,3);
    if (j.contains("channels")&&j["channels"].is_array()) for (auto&x:j["channels"]) safe("Reading a notification channel",[&]{
      chan c; c.id=x.at("id"); c.name=x.at("name"); c.kind=x.at("kind"); c.lang=x.at("lang"); c.on=x.at("on"); c.over=x.at("over"); c.wake=x.at("wake"); c.least=x.at("least"); c.remind=x.at("remind"); c.from=x.at("from"); c.to=x.at("to"); c.set=x.at("set").get<std::map<std::string,std::string>>(); ch_[c.id]=c;
    });
  }
  if (s.is_object()) safe("Reading waiting notifications",[&]{
    for (auto&x:s.at("open")) {live v; v.e=ev_in(x.at("e")); v.lvl=x.at("lvl"); v.taken=x.at("taken"); v.told=x.at("told").get<std::map<std::string,int64_t>>(); on_[v.e.key]=v;}
    for (auto&[k,x]:s.at("wait").items()) if (ch_.count(k)) {line&n=li_[k]; n.why=x.at("why"); n.ok=x.at("ok"); for (auto&y:x.at("q")) {msg m; m.what=y.at("what"); m.e=ev_in(y.at("e")); m.key=m.e.key; m.lvl=y.at("lvl"); m.due=y.at("due"); m.since=y.at("since"); n.q.push_back(m);}}
    for (auto&x:s.at("log")) log_.push_back({x.at(0),x.at(1),x.at(2),x.at(3),x.at(4),x.at(5)});
  });
  th_=std::thread([this]{work();});
}
int64_t notifier::quiet_end(const chan&c,int64_t now) {
  if (c.from<0||c.to<0||c.from==c.to) return 0;
  const std::tm t=local(now); const int m=t.tm_hour*60+t.tm_min; const bool in=c.from<c.to?m>=c.from&&m<c.to:m>=c.from||m<c.to;
  return in?now+((c.to-m+1440)%1440)*60000ll-t.tm_sec*1000ll:0;
}
void notifier::put(const chan&c,msg m,int64_t now) {
  const int64_t q=m.lvl==3&&c.wake?0:quiet_end(c,now);
  m.due=q?q:now+4000;                                      // a moment, so that what happens together is one message
  auto&w=li_[c.id].q; w.push_back(std::move(m)); if (w.size()>200) w.pop_front(); dirty_=true;
}
void notifier::raise(const event&e) {
  std::lock_guard<std::mutex> l(mu_); if (on_.count(e.key)) return;
  live v; v.e=e; v.lvl=level_of(e.kind); if (!v.lvl) return;
  if (on_.size()>=500) return;
  for (auto&[k,c]:ch_) if (c.on&&v.lvl>=c.least) {put(c,{e.key,"new",e,v.lvl,0,0},e.at); v.told[k]=e.at;}
  on_[e.key]=v; dirty_=true;
}
void notifier::clear(const std::string&key,int64_t now) {
  std::lock_guard<std::mutex> l(mu_); auto i=on_.find(key); if (i==on_.end()) return;
  for (auto&[k,t]:i->second.told) {
    auto c=ch_.find(k); if (c==ch_.end()) continue;
    // not told yet: then there is nothing to take back. one that is on its way right now counts as told
    auto&n=li_[k]; bool first=false;
    if (!n.busy) for (auto m=n.q.begin();m!=n.q.end();) {if (m->key==key) {first|=m->what=="new"; m=n.q.erase(m);} else ++m;}
    if (!first&&c->second.on&&c->second.over) put(c->second,{key,"over",i->second.e,i->second.lvl,0,now},now);
  }
  on_.erase(i); dirty_=true;
}
void notifier::taken(const std::string&key) {std::lock_guard<std::mutex> l(mu_); if (auto i=on_.find(key);i!=on_.end()&&!i->second.taken) {i->second.taken=true; dirty_=true;}}
void notifier::tick(int64_t now) {
  std::lock_guard<std::mutex> l(mu_); if (dir_.empty()) return;
  for (auto&o:on_) if (const std::string&key=o.first;!o.second.taken) for (auto&[k,t]:o.second.told) {
    auto c=ch_.find(k); if (c==ch_.end()||!c->second.on||!c->second.remind||now-t<c->second.remind*60000ll) continue;
    const auto&q=li_[k].q; if (std::any_of(q.begin(),q.end(),[&](const msg&m){return m.key==key;})) continue;
    put(c->second,{key,"again",o.second.e,o.second.lvl,0,0},now); t=now;
  }
  for (auto&[k,x]:li_) if (!x.q.empty()&&!x.busy&&x.next<=now) {cv_.notify_all(); break;}
  if (dirty_) save_state();
}
void notifier::flush() {std::lock_guard<std::mutex> l(mu_); if (dirty_&&!dir_.empty()) save_state();}
void notifier::wrote(const std::string&c,const std::string&t,int n,const sent&s,int64_t now) {log_.push_front({now,c,t,s.why,n,s.ok}); if (log_.size()>LOG) log_.pop_back(); dirty_=true;}
void notifier::work() {
  std::unique_lock<std::mutex> l(mu_); bool more=false;    // more: one was sent, so look at the others at once
  while (!end_) {
    if (!more) cv_.wait_for(l,std::chrono::seconds(1));
    if (end_) return;
    more=false;
    for (size_t at=0;at<ch_.size()&&!end_;at++) {
      auto it=std::next(ch_.begin(),(long)at); const chan c=it->second; line&n=li_[c.id]; const int64_t now=clock_ms();
      if (!c.on||n.next>now) continue;
      std::vector<msg> v; for (auto&m:n.q) if (m.due<=now) v.push_back(m); if (v.empty()) continue;
      n.busy=true; l.unlock(); sent s; s.why="error"; safe("A notification",[&]{s=send(c,v,now);}); l.lock();
      auto f=li_.find(c.id); if (f==li_.end()) break; line&w=f->second; w.busy=false; std::string title; words(c,v,title); const int64_t t=clock_ms();
      static const int WAIT[]={30,120,600,1800,3600}; w.tries++;
      const bool again=!s.ok&&s.again&&w.tries<10;          // about six hours
      if (!again) {
        // out of the queue: the ones that were sent, not what came meanwhile
        for (auto&m:v) for (auto q=w.q.begin();q!=w.q.end();++q) if (q->key==m.key&&q->what==m.what&&q->due==m.due) {w.q.erase(q); break;}
        w.tries=0; w.next=0;
      } else w.next=t+1000ll*(s.after?s.after:WAIT[std::min(w.tries-1,4)]);
      w.why=s.ok?"":s.why; if (s.ok) w.ok=t; dirty_=true;
      if (s.ok||!again||w.tries==1) wrote(c.name,title,(int)v.size(),s,t);
      more=true; break;                                    // the map may have changed
    }
  }
}
std::string notifier::words(const chan&c,const std::vector<msg>&v,std::string&title) {
  const int en=c.lang=="en"; std::string all; title.clear(); size_t n=0;
  for (auto&m:v) {
    auto k=KIND.find(m.e.kind); const std::string kind=k==KIND.end()?m.e.kind:en?k->second.second:k->second.first;
    std::string h=m.what=="over"?en?"[Resolved] ":"[กลับสู่ปกติ] ":m.what=="again"?en?"[Reminder] ":"[แจ้งซ้ำ] ":std::string("[")+LV[en][m.lvl]+"] ";
    h+=kind+(m.e.title.empty()?"":(m.e.kind.rfind("group_",0)==0?" ":": ")+cut(m.e.title,200)); if (title.empty()) title=h;
    if (++n>15) continue;
    all+=h+"\n"; if (!m.e.text.empty()&&m.what!="over") all+=cut(m.e.text,300)+"\n";
    if (!m.e.pcs.empty()) {std::string p; size_t i=0; for (auto&x:m.e.pcs) {if (++i>12) break; p+=(p.empty()?"":", ")+x;} all+=(en?"Computers: ":"เครื่อง: ")+p+(m.e.pcs.size()>12?" +"+std::to_string(m.e.pcs.size()-12):"")+"\n";}
    all+=(en?"Since ":"ตั้งแต่ ")+when(m.e.at,"%d/%m %H:%M")+(m.what=="over"?(en?" to ":" ถึง ")+when(m.since,"%d/%m %H:%M"):"")+"\n\n";
  }
  if (n>15) all+=(en?"and "+std::to_string(n-15)+" more in the dashboard":"และอีก "+std::to_string(n-15)+" รายการในแดชบอร์ด")+"\n";
  if (v.size()>1) title+=" (+"+std::to_string(v.size()-1)+")";
  while (!all.empty()&&all.back()=='\n') all.pop_back();
  return all;
}
notifier::sent notifier::send(const chan&c,const std::vector<msg>&v,int64_t now) {
  std::string title; const std::string text=words(c,v,title); auto g=[&](const char*k){auto i=c.set.find(k); return i==c.set.end()?std::string():i->second;};
  auto say=[](const json&j){return j.dump(-1,' ',false,json::error_handler_t::replace);};
  if (c.kind=="telegram") return post(base("https://api.telegram.org")+"/bot"+g("token")+"/sendMessage",say({{"chat_id",g("chat")},{"text",cut(text,3500)},{"disable_web_page_preview",true}}),{});
  if (c.kind=="discord") {std::string u=g("url"); if (const std::string b=base("");!b.empty()) u=b+u.substr(u.find("/api/")); return post(u,say({{"content",cut(text,1900)},{"allowed_mentions",{{"parse",json::array()}}}}),{});}
  if (c.kind=="email") return mail(c.set,title,text+"\n",now);
  json a=json::array(); for (auto&m:v) {json e=ev_out(m.e); e["state"]=m.what=="over"?"resolved":m.what=="again"?"reminder":m.what=="test"?"test":"open"; e["severity"]=lvl_id(m.lvl); if (m.what=="over") e["resolved_at"]=m.since; a.push_back(e);}
  const std::string body=say({{"version",1},{"sent_at",now},{"text",text},{"events",a}}); outnet::heads h;
  if (const std::string s=g("secret");!s.empty()) h.push_back({"X-Signature-256","sha256="+hmac_hex(s,body)});
  return post(g("url"),body,h);
}
bool notifier::test(const std::string&id,sent&r,int64_t now) {
  chan c; {std::lock_guard<std::mutex> l(mu_); auto i=ch_.find(id); if (i==ch_.end()) return false; c=i->second;}
  msg m; m.key="test"; m.what="test"; m.lvl=1; m.e.key="test"; m.e.kind="test"; m.e.at=now; r=sent(); r.why="error";
  safe("A test notification",[&]{r=send(c,{m},now);});
  std::lock_guard<std::mutex> l(mu_); std::string t; words(c,{m},t); wrote(c.name,t,1,r,now); auto&n=li_[id]; if (r.ok) {n.ok=now; n.why.clear(); n.next=0;} else n.why=r.why; return true;
}
std::string notifier::set(chan c,bool keep,std::string&id) {
  static const std::map<std::string,std::set<std::string>> HAS={{"telegram",{"token","chat"}},{"discord",{"url"}},{"email",{"host","port","tls","user","pass","from","to","fp"}},{"webhook",{"url","secret"}}};
  std::lock_guard<std::mutex> l(mu_); auto h=HAS.find(c.kind); if (h==HAS.end()) return "kind";
  const bool fresh=c.id.empty(); if (!fresh&&!ch_.count(c.id)) return "unknown"; if (fresh&&ch_.size()>=MOST) return "full";
  if (c.name.empty()||c.name.size()>200) return "name";
  if ((c.lang!="th"&&c.lang!="en")||c.least<1||c.least>3||c.remind<0||c.remind>10080||(c.remind&&c.remind<5)||c.from<-1||c.from>1439||c.to<-1||c.to>1439||(c.from<0)!=(c.to<0)) return "bad value";
  for (auto i=c.set.begin();i!=c.set.end();) if (!h->second.count(i->first)) {i=c.set.erase(i);} else {if (i->second.size()>2000) return "too long"; for (unsigned char x:i->second) if (x<0x20||x==0x7f) return "bad value"; ++i;}
  auto&s=c.set;
  if (!fresh) {
    const chan&o=ch_[c.id]; if (o.kind!=c.kind) return "kind"; auto was=[&](const char*k){auto i=o.set.find(k); return i==o.set.end()?std::string():i->second;};
    const bool same=c.kind!="email"||(s["host"]==was("host")&&s["port"]==was("port")&&s["tls"]==was("tls")&&s["user"]==was("user"));
    // a password is only ever for the server and the person it was entered for
    if (keep) for (auto&k:h->second) if (secret(k)&&s[k].empty()&&!was(k.c_str()).empty()) {if (!same) return "password again"; s[k]=was(k.c_str());}
  }
  bool tls; std::string host,path; int port;
  if (c.kind=="telegram") {
    const std::string&t=s["token"]; const size_t p=t.find(':'); if (p==std::string::npos||!p||t.size()<20||t.find_first_not_of("0123456789")!=p||t.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-",p+1)!=std::string::npos) return "token";
    const std::string&x=s["chat"]; if (x.empty()||x.size()>64||(x[0]!='@'&&x.find_first_not_of("0123456789",x[0]=='-')!=std::string::npos)) return "chat";
  } else if (c.kind=="discord") {
    if (!outnet::split(s["url"],tls,host,port,path)||!tls||port!=443||(host!="discord.com"&&host!="discordapp.com")||path.rfind("/api/webhooks/",0)!=0) return "url";
  } else if (c.kind=="webhook") {if (!outnet::split(s["url"],tls,host,port,path)) return "url";}
  else {
    if (!outnet::host_ok(s["host"])) return "host";
    if (s["port"].empty()||s["port"].size()>5||s["port"].find_first_not_of("0123456789")!=std::string::npos||std::stoi(s["port"])<1||std::stoi(s["port"])>65535) return "port";
    if (s["tls"]!="tls"&&s["tls"]!="starttls"&&s["tls"]!="none") return "bad value";
    if (s["tls"]=="none"&&!s["user"].empty()) return "no encryption";
    if (!addr_ok(s["from"])) return "from"; const auto v=list_of(s["to"]); if (v.empty()||v.size()>20||!std::all_of(v.begin(),v.end(),addr_ok)) return "to";
    if (!s["fp"].empty()&&(s["fp"].size()!=64||s["fp"].find_first_not_of("0123456789abcdef")!=std::string::npos)) return "bad value";
  }
  if (fresh) c.id=rand_hex(8);
  const auto old=ch_; ch_[c.id]=c; if (!save_defs()) {ch_=old; return "cannot save";}
  auto&n=li_[c.id]; n.next=0; n.tries=0; if (!c.on) n.q.clear(); id=c.id; dirty_=true; return "";
}
bool notifier::drop(const std::string&id,std::string&name) {
  std::lock_guard<std::mutex> l(mu_); auto i=ch_.find(id); if (i==ch_.end()) return false; name=i->second.name;
  ch_.erase(i); li_.erase(id); for (auto&[k,x]:on_) x.told.erase(id); dirty_=true; save_defs(); return true;
}
json notifier::list() const {
  std::lock_guard<std::mutex> l(mu_); json a=json::array(),lv=json::object(),g=json::array();
  for (auto&[k,c]:ch_) {
    json s=json::object(); for (auto&[n,v]:c.set) {if (secret(n)) s["has_"+n]=!v.empty(); else s[n]=v;}
    json x={{"id",c.id},{"name",c.name},{"kind",c.kind},{"lang",c.lang},{"on",c.on},{"over",c.over},{"wake",c.wake},{"least",c.least},{"remind",c.remind},{"from",c.from},{"to",c.to},{"set",s},{"waiting",0},{"why",""},{"ok",0}};
    if (auto i=li_.find(k);i!=li_.end()) {x["waiting"]=i->second.q.size(); x["why"]=i->second.why; x["ok"]=i->second.ok; x["next"]=i->second.next;}
    a.push_back(x);
  }
  for (auto&[k,d]:LEVEL) lv[k]=level_of(k);
  for (auto&n:log_) g.push_back({{"at",n.at},{"chan",n.chan},{"title",n.title},{"why",n.why},{"n",n.n},{"ok",n.ok}});
  return {{"channels",a},{"levels",lv},{"log",g}};
}
