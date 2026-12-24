#include "core.hpp"
#include "wake.hpp"
#include "timeline.hpp"
#include "netinfo.hpp"
#include "alerts.hpp"
#include <iomanip>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>
#include <cctype>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <queue>
#include <ixwebsocket/IXWebSocketServer.h>
#include <ixwebsocket/IXHttpServer.h>
#include "agent/json.hpp"
#include "common/exedir.hpp"
#include "common/tlspin.hpp"
#include "common/keys.hpp"
#include "common/apps.hpp"
#include "common/file_proto.hpp"
#include "common/sites.hpp"
#include <ixwebsocket/IXHttpServer.h>
#include <ixwebsocket/IXSocketTLSOptions.h>
using json=nlohmann::json;

static std::string read_f(const std::string&pth) {
  std::ifstream f(pth,std::ios::binary);
  std::stringstream ss;
  ss<<f.rdbuf();
  return ss.str();
}
static std::string find_dash(std::queue<std::string>& tried) {
  const std::string base=exe_dir();
  for (const char* rel : {"dashboard/index.html","../dashboard/index.html","../../dashboard/index.html","../../../dashboard/index.html"}) {
    std::string path=base+"/"+rel;
    tried.push(path);
    std::error_code ec;
    if (std::filesystem::is_regular_file(path,ec)&&!ec) return path;
  }
  return {};
}
// Puts tmp in place of dst. Some Windows C++ libraries refuse to rename onto an
// existing file, so if the first try fails, remove dst and try again.
static bool replace_file(const std::string&tmp,const std::string&dst) {
  std::error_code ec;
  std::filesystem::rename(tmp,dst,ec);
  if (!ec) return true;
  std::filesystem::remove(dst,ec);
  std::filesystem::rename(tmp,dst,ec);
  if (!ec) return true;
  std::filesystem::remove(tmp,ec);
  return false;
}
int64_t now_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
// lease and rate limits use a steady clock, not the calendar clock (guide section 4)
static int64_t steady_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
const char* status_of(const mah&m,int64_t n) {
  if (n-m.l_s>30000) return "offline";
  else if (m.cpu>=90||m.ram>=90||m.disk>=95) return "crit";
  else if (m.cpu>=80||m.ram>=80||m.disk>=85) return "warn";
  return "ok";
}
// "%41-01" -> "A-01". returns false on a malformed escape
static std::string cookie_in(const std::string&c,const std::string&name);
static bool url_dec(const std::string&in,std::string&out) {
  out.clear();
  for (size_t i=0;i<in.size();i++) {
    if (in[i]=='%') {
      if (i+2>=in.size()||!std::isxdigit((unsigned char)in[i+1])||!std::isxdigit((unsigned char)in[i+2])) return false;
      out+=(char)std::stoi(in.substr(i+1,2),nullptr,16); i+=2;
    } else if (in[i]=='+') out+=' ';
    else out+=in[i];
  }
  return true;
}
// seat map file. same rules as checkLayout() in dashboard/index.html
// {"cols":1..30, "rows":1..50 (optional), "seats":{"<id>":[col,row]},
//  "labels":[{"c","r","w","h","text"}] (optional, text required)}; no two blocks may overlap
static bool check_layout(const json&j,std::string&why) {
  auto is_int=[](const json&v,long lo,long hi){return v.is_number_integer()&&v.get<long>()>=lo&&v.get<long>()<=hi;};
  if (!j.is_object()) {why="not an object"; return false;}
  if (!j.contains("cols")||!is_int(j["cols"],1,30)) {why="cols must be 1-30"; return false;}
  long cols=j["cols"].get<long>(), rows=50;
  if (j.contains("rows")) {
    if (!is_int(j["rows"],1,50)) {why="rows must be 1-50"; return false;}
    rows=j["rows"].get<long>();
  }
  if (!j.contains("seats")||!j["seats"].is_object()) {why="seats must be an object"; return false;}
  struct box {long c,r,w,h;};
  std::vector<box> bs;
  for (auto&[id,p]:j["seats"].items()) {
    if (id.empty()||id.size()>64) {why="bad seat id"; return false;}
    if (!p.is_array()||p.size()!=2||!is_int(p[0],0,cols-1)||!is_int(p[1],0,rows-1)) {why="bad seat "+id; return false;}
    bs.push_back({p[0].get<long>(),p[1].get<long>(),1,1});
  }
  if (j.contains("labels")) {
    if (!j["labels"].is_array()||j["labels"].size()>1500) {why="labels must be a list"; return false;}
    for (auto&lb:j["labels"]) {
      if (!lb.is_object()||!lb.contains("c")||!lb.contains("r")||!lb.contains("w")||!lb.contains("h")) {why="bad label"; return false;}
      if (!is_int(lb["c"],0,cols-1)||!is_int(lb["r"],0,rows-1)||!is_int(lb["w"],1,cols)||!is_int(lb["h"],1,rows)) {why="bad label"; return false;}
      box b{lb["c"].get<long>(),lb["r"].get<long>(),lb["w"].get<long>(),lb["h"].get<long>()};
      if (b.c+b.w>cols||b.r+b.h>rows) {why="label outside the room"; return false;}
      if (!lb.contains("text")||!lb["text"].is_string()||lb["text"].get<std::string>().find_first_not_of(" \t")==std::string::npos
          ||lb["text"].get<std::string>().size()>160) {why="label needs text (up to 40 characters)"; return false;}
      bs.push_back(b);
    }
  }
  for (size_t a=0;a<bs.size();a++) for (size_t b=a+1;b<bs.size();b++)
    if (bs[a].c<bs[b].c+bs[b].w&&bs[b].c<bs[a].c+bs[a].w&&bs[a].r<bs[b].r+bs[b].h&&bs[b].r<bs[a].r+bs[a].h) {why="two blocks overlap"; return false;}
  return true;
}
// one seat or label per line, so the file stays easy to edit by hand
static std::string fmt_layout(const json&j) {
  auto d=[](const json&v){return v.dump(-1,' ',false,json::error_handler_t::replace);};
  std::string o="{\n  \"cols\": "+d(j["cols"]);
  if (j.contains("rows")) o+=",\n  \"rows\": "+d(j["rows"]);
  o+=",\n  \"seats\": {";
  bool first=true;
  for (auto&[id,p]:j["seats"].items()) {
    o+=std::string(first?"":",")+"\n    "+d(json(id))+": ["+d(p[0])+", "+d(p[1])+"]";
    first=false;
  }
  o+=first?"}":"\n  }";
  if (j.contains("labels")&&!j["labels"].empty()) {
    o+=",\n  \"labels\": [";
    first=true;
    for (auto&lb:j["labels"]) {
      o+=std::string(first?"":",")+"\n    {\"c\": "+d(lb["c"])+", \"r\": "+d(lb["r"])+", \"w\": "+d(lb["w"])+", \"h\": "+d(lb["h"])+", \"text\": "+d(lb["text"])+"}";
      first=false;
    }
    o+="\n  ]";
  }
  return o+"\n}\n";
}
static bool is_loopback(const std::string&ip) {
  return ip=="::1"||ip.rfind("127.",0)==0||ip.rfind("::ffff:127.",0)==0;
}
// ---------- times of the schedules, on this computer's clock ----------
static std::tm local_tm(int64_t ms) {
  std::time_t t=(std::time_t)(ms/1000);
  std::tm u{};
#ifdef _WIN32
  localtime_s(&u,&t);
#else
  localtime_r(&t,&u);
#endif
  return u;
}
static std::string local_text(int64_t ms,const char*f) {
  std::tm u=local_tm(ms);
  char b[32]; std::strftime(b,sizeof b,f,&u);
  return b;
}
// exactly the digits of f ("dd:dd"), nothing else
static bool shaped(const std::string&s,const char*f) {
  if (s.size()!=std::strlen(f)) return false;
  for (size_t i=0;i<s.size();i++) if (f[i]=='d'?(s[i]<'0'||s[i]>'9'):s[i]!=f[i]) return false;
  return true;
}
static bool sched_ok(const core::schedule&s) {
  if (s.action!="shutdown"&&s.action!="reboot") return false;
  if (s.kind=="all"?!s.target.empty():((s.kind!="pc"&&s.kind!="group")||s.target.empty())) return false;
  if (!shaped(s.time,"dd:dd")||s.time>"23:59"||s.time[3]>'5') return false;
  if (s.date.empty()==s.days.empty()) return false;          // once, or every week
  for (int d:s.days) if (d<0||d>6) return false;
  if (s.days.empty()) {
    if (!shaped(s.date,"dddd-dd-dd")) return false;
    std::tm t{};
    t.tm_year=std::stoi(s.date.substr(0,4))-1900; t.tm_mon=std::stoi(s.date.substr(5,2))-1; t.tm_mday=std::stoi(s.date.substr(8,2));
    t.tm_hour=12; t.tm_isdst=-1;
    const int mon=t.tm_mon,day=t.tm_mday;
    if (std::mktime(&t)==(std::time_t)-1||t.tm_mon!=mon||t.tm_mday!=day) return false;   // 31 february
  }
  return true;
}
// the first time it runs after "after"; 0: never. s must be sched_ok
static int64_t next_run(const core::schedule&s,int64_t after) {
  const int h=std::stoi(s.time.substr(0,2)),m=std::stoi(s.time.substr(3,2));
  for (int d=0;d<=7;d++) {
    std::tm t=local_tm(after);
    if (s.days.empty()) {t.tm_year=std::stoi(s.date.substr(0,4))-1900; t.tm_mon=std::stoi(s.date.substr(5,2))-1; t.tm_mday=std::stoi(s.date.substr(8,2));}
    else t.tm_mday+=d;
    t.tm_hour=h; t.tm_min=m; t.tm_sec=0; t.tm_isdst=-1;      // mktime works out the rest
    const std::time_t at=std::mktime(&t);
    const bool on=s.days.empty()||std::count(s.days.begin(),s.days.end(),t.tm_wday)>0;
    if (at!=(std::time_t)-1&&on&&(int64_t)at*1000>after) return (int64_t)at*1000;
    if (s.days.empty()) break;
  }
  return 0;
}

static json web_json(const core::web_state&w) {
  return {{"on",w.on},{"running",w.running},{"ip",w.ip},{"dns",w.dns},{"err",w.err},{"up",w.up},{"cert",{{"on",w.ca_until>0},{"since",w.ca_since},{"until",w.ca_until}}}};
}
static json b_snp(const std::vector<mah>&snp,const std::vector<core::removed_pc>&rm,int64_t n,const history&h,const std::vector<alert>&al,const std::vector<core::pc_group>&gr,const std::vector<core::schedule>&sc,const std::vector<core::blocklist>&bl,const core::web_state&w) {
  json arr=json::array();
  for (auto&m:snp) {
    arr.push_back({
      {"id",m.id},{"ip",m.ip},{"os",m.os},
      {"status",status_of(m,n)},
      {"cpu",m.cpu},{"ram",m.ram},{"disk",m.disk},
      {"rx",m.rx},{"tx",m.tx},{"maint",m.maint?json(m.maint_text):json()},{"dev",m.dev},{"look",m.look},{"sw",m.sw},{"docker",m.docker},{"health",m.health},{"crashes",m.crashes},{"hangs",m.hangs},{"crash_at",m.crash_at},
      {"age",n-m.l_s},
      {"abn",h.abnormal(m.id,n)},
      {"learn",h.learning(m.id,n)},
      {"name",m.name},{"desc",m.desc},
      {"cpu_model",m.cpu_model},{"cores",m.cores},{"ram_tot_mb",m.ram_tot_mb},
      {"remote",m.remote},{"input",m.input},{"draw",m.draw},{"locked",m.locked},{"block",m.block},{"focus",m.focus},{"web",m.web},{"ws",m.ws},{"ws_why",m.ws_why},{"ws_guard",m.ws_guard},{"ws_ca",m.ws_ca},{"as",m.as},{"as_why",m.as_why},{"helper",m.helper},{"fs",m.fs},{"hfs",m.hfs},{"svc",m.svc},{"wake",m.wake},
      {"hit",m.hit_at?json{{"app",m.hit},{"why",m.hit_why},{"at",m.hit_at},{"site",m.hit_site}}:json()}
    });
  }
  json ra=json::array();
  for (auto&r:rm) ra.push_back({{"id",r.id},{"name",r.name},{"at",r.at}});

  json aa=json::array();                                   
  for (auto&a:al) {                                        
    aa.push_back({{"kind",a.kind},{"group",a.group},{"n",a.n},{"total",a.total},
                  {"since",a.since},{"ids",a.ids}});
  }                                                        
  json ga=json::array();
  for (auto&g:gr) ga.push_back({{"id",g.id},{"name",g.name},{"ids",g.ids}});
  json sa=json::array();
  for (auto&s:sc) {
    json bad=json::array();
    int done=0;
    for (auto&r:s.res) {if (r.st==200) done++; else bad.push_back({{"id",r.id},{"st",r.st},{"why",r.why}});}
    sa.push_back({{"id",s.id},{"action",s.action},{"kind",s.kind},{"target",s.target},{"time",s.time},{"date",s.date},
                  {"days",s.days},{"next",s.next},{"last",s.last},{"missed",s.missed},{"done",done},{"bad",bad}});
  }
  json ba=json::array();
  for (auto&b:bl) ba.push_back({{"id",b.id},{"name",b.name},{"kind",b.kind},{"target",b.target},{"apps",b.apps},{"sites",b.sites},{"on",b.on}});
  // clock: schedules go by this computer's clock, which may not be the browser's
  return {{"type","snapshot"},{"ts",n},{"machines",arr},{"removed",ra},{"alerts",aa},{"groups",ga},{"schedules",sa},{"blocklists",ba},
          {"web",web_json(w)},{"clock",local_text(n,"%Y-%m-%dT%H:%M")}};
}

constexpr size_t MAX_LOCK_TEXT=200;          // characters: to be read from a chair
static std::string clean_message(const std::string&in,std::string&why,size_t most=500);
core::core()=default;
// the result of a command, for the audit log
static std::string ctl_say(const core::ctl_res&r) {
  const char*s=r.st==200?"done":r.st==403?"refused by the agent (--no-control)":r.st==409?"computer offline"
    :r.st==423?"skipped, the server runs on it":r.st==429?"too soon":r.st==501?"the agent is too old":r.st==502?"failed on the computer"
    :r.st==504?"no answer from the agent":"unknown";
  return s+(r.why.empty()||r.st==403?std::string():": "+r.why);
}
core::~core() {stop();}

void core::log(lvl l,const std::string&s) {if (on_log) on_log(l,s);}

// metrics from a signed-in agent connection; id is the one it signed in as, whatever the
// message says, so a pc cannot send data in another pc's name
void core::hmsg(const std::string&ip,const std::string&aid,const std::string&txt) {
  try {
    json j=json::parse(txt,nullptr,false);
    if (j==nlohmann::json::value_t::discarded)return;
    if (!j.is_object())return;
    if (j.value("type","")!="metrics")return;
    std::string id=aid;
    if (id.empty()) return;
    double cpu=j.value("cpu",0.0),ram=0;
    if (j.contains("ram")&&j["ram"].is_object())ram=j["ram"].value("per",0.0);
    double tx=0,rx=0;
    if (j.contains("net")&&j["net"].is_object()){tx=j["net"].value("tx_kbps",0.0);rx=j["net"].value("rx_kbps",0.00);}
    double disk=0;
    if (j.contains("disk")&&j["disk"].is_object())disk=j["disk"].value("per",0.0);
    std::string os=j.value("os","");
    if (!std::isfinite(cpu) || !std::isfinite(ram) || !std::isfinite(disk) || !std::isfinite(rx) || !std::isfinite(tx))return;
    if (cpu<0 || cpu>100 || ram<0 || ram>100 || disk<0 || disk>100 || rx<0 || tx<0) return;
    int64_t now=now_ms();
    {
    std::lock_guard<std::mutex> lock(mu_);
    if (removed_.count(id)) return;    // removed on the dashboard: ignored until added back
    mah&m=mah_[id];
    m.id=id;
    m.ip=ip;
    const std::string v4=ip.rfind("::ffff:",0)==0?ip.substr(7):ip;
    if (std::string&a=addr_[id];a!=v4) {a=v4; addr_new_=true;}
    m.cpu=cpu;
    m.ram=ram;
    m.tx=tx;
    m.rx=rx;
    m.disk=disk;
    m.l_s=now;
    m.os=os;
    if (j.contains("health")&&j["health"].is_object()) {
      const json&h=j["health"]; json o=json::object();
      const auto num=[](const json&x,const char*k,double lo,double hi){return x.contains(k)&&x[k].is_number()&&x[k].get<double>()>=lo&&x[k].get<double>()<=hi;};
      if (num(h,"up",0,1e10)) o["up"]=(int64_t)h["up"].get<double>();
      if (num(h,"temp",1,150)) o["temp"]=(int)h["temp"].get<double>();
      if (h.contains("bat")&&h["bat"].is_object()&&num(h["bat"],"per",0,100)) {
        const json&b=h["bat"]; json&t=o["bat"]; t={{"per",(int)b["per"].get<double>()},{"plug",b.contains("plug")&&b["plug"]==true}};
        if (num(b,"health",1,100)) t["health"]=(int)b["health"].get<double>();
        if (num(b,"cycles",1,100000)) t["cycles"]=(int)b["cycles"].get<double>();
      }
      m.health=std::move(o);
    }
    }
    hist_->add(id,now,cpu,rx,tx); trend_.add(id,{cpu,ram,disk,rx,tx},now);
  } catch (json::exception&) {return;}
}

bool core::start(std::string&err) {
  if (run_) return true;
  if (!meta_loaded_) {load_meta(); meta_loaded_=true;}
  static bool tls_ok=tls_global_init();      // also feeds the random numbers for keys
  if (!keys_) {
    auto k=std::make_unique<agent_keys>(exe_dir()+"/agents.json");
    k->rotate_ms=rotate_ms;
    if (!tls_ok||!k->load(err)) {err="agent keys: "+(tls_ok?err:std::string("no random numbers")); log(lvl::err,err); return false;}
    keys_=std::move(k);
  }
  if (!auth_) {
    auto a=std::make_unique<auth>(exe_dir());
    if (!a->load(err)) {err="teacher login: "+err; log(lvl::err,err); return false;}
    auth_=std::move(a);
  }
  if (!auth_->has_password()) log(lvl::warn,"No administrator password yet: set it in the server window, with server --set-password, or in the dashboard on this computer");
  log(lvl::info,"Join key is available in the server window; each new PC gets its own key after joining");
  if (!hist_) {
    hist_=std::make_unique<history>(hist);
    size_t pts=hist_->load(); trend_.open(hist.dir.empty()?std::filesystem::path():std::filesystem::path(hist.dir)/"trends");
    log(lvl::info,"History: "+std::to_string(pts)+" saved points loaded from "+(hist.dir.empty()?std::string("(memory only)"):hist.dir+"/")+", learning "+std::to_string(hist.learn_ms/60000)+" min");
  }
  {
    netif rst=ipvfour();
    std::lock_guard<std::mutex> lock(mu_);
    net_=rst;
  }
  if (net_.net_ip.empty()) log(lvl::warn,"Network IPv4 not found");
  else log(lvl::info,"Network interface: "+net_.net_inter+", local ip: "+net_.net_ip);

  // tls for both ports: agents use wss://, the dashboard https://
  static bool tls_ready=tls_global_init();
  if (!tls_ready) {err="TLS could not be initialised"; log(lvl::err,err); return false;}
  {
    tls_id t;
    if (!load_or_make_cert(exe_dir(),t,err)) {err="TLS certificate: "+err; log(lvl::err,err); return false;}
    std::lock_guard<std::mutex> lock(mu_);
    tls_=t;
  }
  log(lvl::info,"TLS certificate: "+tls_.cert);
  log(lvl::info,"Agent pin: "+fp_pin(tls_.fp)+"  (agent --pin "+fp_pin(tls_.fp)+")");
  ix::SocketTLSOptions tlso;
  tlso.tls=true;
  tlso.certFile=tls_.cert;
  tlso.keyFile=tls_.key;
  tlso.caFile="NONE";                // clients do not present certificates

  // backlog 128 (ixwebsocket's default is 5): a classroom of pcs reconnecting at once after
  // a restart must not be turned away
  // (and at most 128 connections): every pc may have two, the agent and the helper
  wsr_=std::make_unique<ix::WebSocketServer>(ws_port,"0.0.0.0",512,2048);   // a computer has two: its agent and its helper
  wsr_->setTLSOptions(tlso);
  wsr_->setOnClientMessageCallback([this](std::shared_ptr<ix::ConnectionState> state,ix::WebSocket&ws,const ix::WebSocketMessagePtr&msg){
    try {
    switch (msg->type) {
      case ix::WebSocketMessageType::Open: {
        // every connection on this port is an agent and must sign in (the dashboard uses https)
        agent_open(ws,state->getRemoteIp());
        log(lvl::info,"agent connected: "+state->getRemoteIp());
        break;
      }
        case ix::WebSocketMessageType::Close: {
        std::string seen;                        // its screen was being viewed in full resolution
        {
          std::lock_guard<std::mutex> lock(mu_);
          for (const auto&[rid,v]:remote_) if (v.agent.get()==&ws) seen=rid;
        }
        if (!seen.empty()) view_end(seen,nullptr,4410,"computer disconnected");
        std::vector<std::string> terms;
        {
          std::lock_guard<std::mutex> lock(mu_);
          for (const auto&[t,v]:terms_) if (v.helper.get()==&ws) terms.push_back(t);
        }
        for (auto&t:terms) term_end(t,4410,"computer disconnected");
        std::string left;
        {
          std::lock_guard<std::mutex> lock(mu_);
          auto it=conns_.find(&ws);
          if (it!=conns_.end()) {
            if (it->second.authed&&!it->second.helper) left=it->second.id;
            if (!it->second.id.empty()) {frames_.erase(it->second.id); thumbs_.erase(it->second.id);}   // no stale frame left behind
            conns_.erase(it);
          }
          fs_cv_.notify_all();
        }
        if (!left.empty()) shots_.gone(left);
        log(lvl::info,"agent disconnected: "+state->getRemoteIp());
        break;
      }
      case ix::WebSocketMessageType::Error:
        log(lvl::err,"An error has occur: "+msg->errorInfo.reason);
        break;
      case ix::WebSocketMessageType::Message: {
        if (msg->binary) {                       // screen frame
          bool helper;
          {std::lock_guard<std::mutex> lock(mu_); auto it=conns_.find(&ws); helper=it!=conns_.end()&&it->second.helper;}
          if (!msg->str.empty()&&msg->str[0]=='R'&&msg->str.size()>=25) {     // a piece of a file that was asked for
            uint64_t n=0; for (int i=1;i<9;i++) n=n<<8|(unsigned char)msg->str[(size_t)i];
            bool ours; {std::lock_guard<std::mutex> lock(mu_); auto it=fs_wait_.find(n); ours=it!=fs_wait_.end()&&it->second.ws==&ws;}
            if (ours) {fs_came(ws,n,{200,"",msg->str.substr(9),true}); break;}
          }
          if (!helper&&!msg->str.empty()&&msg->str[0]=='S') chat_piece(ws,msg->str);
          else if (!helper&&msg->str.size()>11&&msg->str[0]=='P') {            // a screenshot
            if (msg->str.size()>9+shots::MAX_PIC||msg->str.compare(9,2,"\xff\xd8")!=0) break;
            uint64_t n=0; for (size_t i=1;i<9;i++) n=n<<8|(unsigned char)msg->str[i];
            std::string id; {std::lock_guard<std::mutex> lock(mu_); auto it=conns_.find(&ws); if (it!=conns_.end()&&it->second.authed&&!removed_.count(it->second.id)) id=it->second.id;}
            if (!id.empty()&&shots_.came(n,id,msg->str.substr(9),"",now_ms())) shot_ask();
          }
          else if (helper) helper_out(ws,msg->str);
          else if (rp::is_frame(msg->str)) remote_frame(ws,msg->str);
          else agent_frame(ws,msg->str);
          break;
        }
        agent_msg(ws,state->getRemoteIp(),msg->str);
        break;
      }
      default: break;
    }
    } catch (const std::exception&e) {
      log(lvl::err,std::string("Agent callback error: ")+e.what());
      ws.close();
    }
  });
  auto rc=wsr_->listen();
  if (!rc.first) {
    err="WebSocket port "+std::to_string(ws_port)+": "+rc.second;
    log(lvl::err,err);
    wsr_.reset();
    return false;
  }
  wsr_->start();
  log(lvl::info,"Agents can connect on port "+std::to_string(ws_port));

  out_.open(exe_dir()+"/shared-files");
  ups_.open(exe_dir()+"/updates");
  chat_.open(exe_dir()+"/student-messages");
  polls_.open(exe_dir()+"/polls.json");
  works_.open(exe_dir()+"/assignments");
  help_.open(exe_dir()+"/help.json"); inc_.open(exe_dir()+"/incidents.json");
  for (auto&i:help_.list(false)) for (auto&p:i.pcs) chat_.hand(p,true,i.at);     // still waiting after a restart
  lessons_.open(exe_dir()+"/lessons.json");
  inv_.open(exe_dir()+"/inventory.json"); comply_.open(exe_dir()+"/comply.json"); wear_.open(exe_dir()+"/wear.json"); topo_.open(exe_dir()+"/topo.json"); mon_.open(exe_dir()); api_keys_.open(exe_dir()+"/api.json"); ai_.open(exe_dir()+"/aiuse.json"); note_.open(exe_dir());
  sw_.open(std::filesystem::u8path(exe_dir()));
  load_crashes(); started_=now_ms(); seen_load();
  // the report of a class session has what teachers did: "name (address)" in the log
  auth_->heard=[this](const std::string&by,const std::string&what){
    const size_t k=by.find(" (");
    if (k==std::string::npos||what.rfind("not allowed",0)==0||what.rfind("class session ",0)==0) return;
    const std::string c=tl_cat(what);
    if (c=="control"||c=="block"||c=="ask") lessons_.act(now_ms(),by.substr(0,k),what);
  };
  http_=std::make_unique<ix::HttpServer>(http_port,"0.0.0.0",128);
  http_->setTLSOptions(tlso);
  http_->setOnConnectionCallback(
    [this](ix::HttpRequestPtr rq,std::shared_ptr<ix::ConnectionState> state)->ix::HttpResponsePtr {
      return http(rq,state->getRemoteIp());
    }
  );
  // the full-resolution view: a websocket on the dashboard's own port, so the browser needs no
  // second certificate exception
  static_cast<ix::WebSocketServer&>(*http_).setOnConnectionCallback(
    [this](std::weak_ptr<ix::WebSocket> w,std::shared_ptr<ix::ConnectionState> state) {
      auto ws=w.lock();
      if (!ws) return;
      ws->setOnMessageCallback([this,w,state](const ix::WebSocketMessagePtr&msg){
        auto me=w.lock();
        if (!me) return;
        try {
          if (msg->type==ix::WebSocketMessageType::Open) {
            auto h=[&](const char*k){auto it=msg->openInfo.headers.find(k); return it==msg->openInfo.headers.end()?std::string():it->second;};
            if (msg->openInfo.uri=="/share") share_open(me,state->getRemoteIp(),cookie_in(h("Cookie"),"ci_session"),h("Origin"),h("Host"));
            else if (msg->openInfo.uri.rfind("/terminal?",0)==0) term_open(me,state->getRemoteIp(),msg->openInfo.uri,h("Cookie"),h("Origin"),h("Host"));
            else view_open(me,state->getRemoteIp(),msg->openInfo.uri,h("Cookie"),h("Origin"),h("Host"));
          } else if (msg->type==ix::WebSocketMessageType::Message) {
            share_msg(*me,msg->str,msg->binary);
            term_msg(*me,msg->str,msg->binary);
            if (!msg->binary&&msg->str.size()<=8192) view_msg(*me,msg->str);   // the longest: 1024 numbers of a line
          } else if (msg->type==ix::WebSocketMessageType::Close) {
            std::string id,term; int sh=0;
            {
              std::lock_guard<std::mutex> lock(mu_);
              for (const auto&[rid,v]:remote_) if (v.view==me) id=rid;
              for (const auto&[t,v]:terms_) if (v.view==me) term=t;
              for (const auto&[k,v]:shares_) if (v.view==me) sh=k;
            }
            if (sh) share_end(sh,0,"");
            if (!term.empty()) term_end(term,0,"");
            if (!id.empty()) view_end(id,me.get(),0,"");
          }
        } catch (const std::exception&e) {
          log(lvl::err,std::string("Viewer callback error: ")+e.what());
          me->close();
        }
      });
    });
  auto hr=http_->listen();
  if (!hr.first) {
    err="HTTP port "+std::to_string(http_port)+": "+hr.second;
    log(lvl::err,err);
    http_.reset();
    wsr_->stop();
    wsr_.reset();
    return false;
  }
  http_->start();
  log(lvl::info,"Dashboard is served at https://"+(net_.net_ip.empty()?std::string("127.0.0.1"):net_.net_ip)+":"+std::to_string(http_port));

  run_=true;
  th_=std::thread([this]{loop();});
  sched_th_=std::thread([this]{sched_loop();});
  web_th_=std::thread([this]{web_loop();});
  {
    std::lock_guard<std::mutex> lock(web_mu_);
    ca_=webca::load(exe_dir());
    std::error_code e;
    if (!ca_&&std::filesystem::exists(exe_dir()+"/webca.pem",e)) log(lvl::err,"The blocked page certificate (webca.pem) cannot be used: replace it in the dashboard");
    web_.page(ca_);
    std::lock_guard<std::mutex> l2(mu_);
    ca_fp_=ca_?ca_->fp():"";
  }
  web_apply();
  return true;
}

void core::loop() {
  int tick=0; bool poll_up=false;
  astate alert_st;
  std::set<std::string> alerts_on;   // kind|group of the alerts already logged
  while (run_) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!run_) break;
    {
      // connections that did not sign in within 10 s (refused, or never tried)
      std::vector<std::shared_ptr<ix::WebSocket>> late;
      int64_t t=now_ms();
      for (const auto&c:wsr_->getClients()) {
        std::lock_guard<std::mutex> lock(mu_);
        auto it=conns_.find(c.get());
        if (it!=conns_.end()&&!it->second.authed&&t-it->second.opened>10000) late.push_back(c);
      }
      for (auto&w:late) w->close();
    }
    {
      // viewers whose login ended (logout, new password, 12 h), and computers that were removed
      std::vector<std::pair<std::string,std::string>> on;
      std::set<std::string> gone;
      {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto&[id,v]:remote_) {on.push_back({id,v.token}); if (removed_.count(id)) gone.insert(id);}
      }
      for (auto&[id,tok]:on) {
        if (!auth_->session(tok,now_ms())) view_end(id,nullptr,4401,"login ended");
        else if (gone.count(id)) view_end(id,nullptr,4404,"computer removed");
      }
      std::vector<std::pair<std::string,std::string>> terms;
      gone.clear();
      {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto&[id,v]:terms_) {terms.push_back({id,v.token}); if (removed_.count(v.pc)) gone.insert(id);}
      }
      for (auto&[id,tok]:terms) {
        if (auth_->session(tok,now_ms()).role<ADMIN) term_end(id,4401,"login ended");
        else if (gone.count(id)) term_end(id,4404,"computer removed");
      }
    }
    if (++tick%10==0) {
      // keys that got old while their pc stayed connected
      std::vector<std::pair<std::shared_ptr<ix::WebSocket>,std::string>> on;
      for (const auto&c:wsr_->getClients()) {
        std::lock_guard<std::mutex> lock(mu_);
        auto it=conns_.find(c.get());
        if (it!=conns_.end()&&it->second.authed&&!it->second.rekeying) on.push_back({c,it->second.id});
      }
      for (auto&[w,id]:on) offer_rotation(*w,id);
    }
    std::vector<mah> snp=machines();
    {
      const auto hs=helpers();
      std::set<std::string> dk,si,fs,sv,ma,lo;
      {std::lock_guard<std::mutex> lock(mu_); for (auto&[k,c]:conns_) if (c.authed) {if (c.fs) fs.insert(c.id); if (c.svc) sv.insert(c.id); if (c.docker) dk.insert(c.id); if (c.sw) si.insert(c.id); if (c.look) lo.insert(c.id);} for (auto&[k,v]:macs_) ma.insert(k);}
      for (auto&m:snp) {m.helper=hs.count(m.id)>0; m.fs=fs.count(m.id)>0; m.hfs=fs.count(hp::key_id(m.id))>0; m.svc=sv.count(hp::key_id(m.id))>0; m.docker=dk.count(hp::key_id(m.id))>0; m.sw=si.count(hp::key_id(m.id))>0; m.wake=ma.count(m.id)>0; m.look=lo.count(m.id)>0;}
    }
    int64_t n=now_ms();
    watch_pcs(snp,n);
    for (int k=0;k<4;k++) inv_tick();
    trend_.flush(n); ai_tick(); ai_.flush(n); api_keys_.flush(n); mon_tick(); topo_tick(); topo_.flush(n); inv_.flush(n); sw_tick(); dock_tick(); share_tick();
    {size_t k; {std::lock_guard<std::mutex> lock(mu_); k=mah_.size();} if (k!=seen_n_||tick%300==299) {seen_n_=k; seen_save();}}
    if (tick%60==0) {
      for (const auto&m:snp) if (std::string(status_of(m,n))!="offline") {
        wear::now_of x; x.disk=m.disk; const json&h=m.health;
        if (h.is_object()) {
          if (h.contains("temp")) x.temp=h["temp"].get<int>();
          if (h.contains("up")) x.up=h["up"].get<int64_t>();
          if (h.contains("bat")&&h["bat"].contains("health")) x.bat=h["bat"]["health"].get<int>();
        }
        wear_.add(m.id,x,n);
      }
      wear_.save(false,n);
    }
    std::vector<mrow> rows;
    rows.reserve(snp.size());
    for (const auto&m:snp) {
      if (m.maint||m.l_s<started_) continue; // no group alerts because of it, or of one that was off before the server started
      mrow r;
      r.id=m.id;
      r.status=status_of(m,n);
      r.rx=m.rx;
      r.tx=m.tx;
      rows.push_back(std::move(r));
    }
    {
      std::map<std::string,bool> up;
      for (const auto&r:rows) up[r.id]=false;
      // a connection that ends counts at once, one that is silent when the dashboard says "offline"
      {std::lock_guard<std::mutex> lock(mu_); for (auto&[k,c]:conns_) if (c.authed&&!c.helper) if (auto i=up.find(c.id);i!=up.end()) i->second=true;}
      for (const auto&r:rows) if (r.status=="offline") up[r.id]=false;
      lesson_tick(up);
    }
    {
      // a computer that stays critical for five minutes. it has to be well for one minute before that is over
      std::map<std::string,int64_t> was; was.swap(crit_);
      for (const auto&m:snp) {
        const std::string st=m.maint?"ok":status_of(m,n),k="pc_crit|"+m.id; auto w=was.find(m.id);
        if (st=="crit") {
          crit_[m.id]=w!=was.end()&&w->second>0?w->second:n;
          if (n-crit_[m.id]>=300000) {char b[64]; snprintf(b,sizeof b,"CPU %.0f%%, RAM %.0f%%, disk %.0f%%",m.cpu,m.ram,m.disk); note_.raise({k,"pc_crit",m.name.empty()?m.id:m.name,b,{},crit_[m.id]});}
        } else if (w!=was.end()) {
          const int64_t well=w->second<0?w->second:-n;       // below zero: well since then
          if (n+well>=60000) note_.clear(k,n); else crit_[m.id]=well;
        }
      }
      note_.tick(n);
    }
    std::vector<alert> al=eval_alerts(rows,alert_st,n);
    // log when a group alert starts or clears, not on every tick while it lasts
    std::set<std::string> now_on;
    for (const auto&a:al) {
      std::string k=a.kind+"|"+a.group;
      now_on.insert(k);
      if (!alerts_on.count(k)||tick%30==0) {               // computers that joined later are added
        cases::item i,o; bool fresh; i.key=k; i.kind=a.kind; i.title=a.group; i.pcs=a.ids; inc_.cause(i,n,o,fresh); tell(o);
        if (fresh&&auth_) auth_->audit("server","incident: "+a.kind+" in group "+a.group);
      }
      if (!alerts_on.count(k))
        log(lvl::warn,"Group alert: "+a.kind+" in group "+a.group+" ("+std::to_string(a.n)+"/"+std::to_string(a.total)+" computers)");
    }
    for (const auto&k:alerts_on)
      if (!now_on.count(k)) {
        inc_.over(k,n); note_.clear(k,n);
        size_t bar=k.find('|');
        log(lvl::info,"Group alert cleared: "+k.substr(0,bar)+" in group "+k.substr(bar+1));
      }
    alerts_on=std::move(now_on);
    {std::lock_guard<std::mutex> lock(mu_); alerts_=al;}
    thumb_tick(tick);
    upd_tick();
    if (tick%60==0) chat_.tick(now_ms());
    shot_ask();                              // also what takes too long
    if (tick%10==0) {
      for (auto&i:help_.tick(now_ms(),0,12ll*3600*1000)) for (auto&p:i.pcs) {chat_.hand(p,false,0); push_desk(p);}     // from yesterday
      inc_.tick(now_ms(),10*60*1000,0);
    }
    if (works_.tick(now_ms())) push_desk("");  // a deadline
    {
      std::vector<std::string> over;
      {std::lock_guard<std::mutex> lock(mu_); for (auto&f:focus_) if (f.until&&f.until<=now_ms()) {f.until=0; over.push_back(f.name);}}
      for (auto&x:over) auth_->audit("server","focus mode \""+x+"\" is over");
      if (!over.empty()) {save_meta(); push_focus();}
    }
    {
      question p; const bool up=polls_.last(p)&&p.live(now_ms());
      if (poll_up&&!up) push_desk("");       // the result has been on the screens for long enough
      poll_up=up;
    }
    for (auto&f:out_.tick(now_ms())) {
      file_result(f);
      std::vector<std::string> ids; for (auto&t:f.to) ids.push_back(t.first);
      push_files(ids);
    }
        {
      // leases that ran out -> send on:false + audit (outside the lock); bandwidth caps (guide 5.4)
      std::vector<std::string> lapsed;
      std::string worst;
      bool over=false;
      {
        std::lock_guard<std::mutex> lock(mu_);
        int64_t st=steady_ms();
        for (auto it=watch_.begin();it!=watch_.end();)
          if (it->second<=st) {lapsed.push_back(it->first); frames_.erase(it->first); frate_.erase(it->first); it=watch_.erase(it);}
          else ++it;
        size_t total=0,mx=0;
        for (auto&[fid,dq]:frate_) {
          while (!dq.empty()&&st-dq.front().first>1000) dq.pop_front();
          size_t b=0; for (auto&e:dq) b+=e.second;
          total+=b; if (b>mx) {mx=b; worst=fid;}
        }
        over=(tick%5==0)&&(total>sp::TOTAL_KBPS*1024||mx>sp::PER_VIEWER_KBPS*1024);
      }
      for (auto&lid:lapsed) {
        send_stream(lid,false,0,0,0);
        if (auth_) auth_->audit("server","watch stop (lease expired) "+lid);
      }
      if (over&&!worst.empty()) send_stream(worst,true,1,40,320);   // lower the cap of the heaviest computer
    }
    try {
      json sn=b_snp(snp,removed(),n,*hist_,al,groups(),schedules(),blocklists(),web());
      json na=json::array();
      for (auto&x:notices()) na.push_back({{"id",x.id},{"at",x.at},{"kind",x.kind},{"pc",x.pc},{"what",x.what}});
      sn["notices"]=na; sn["autostart"]=autostart_.load(); sn["notify"]=notify(); sn["asleep"]=asleep();
      {
        json c=json::object();
        for (auto&[id,x]:chat_.sums()) c[id]={{"fresh",x.fresh},{"all",x.all},{"hand",x.hand}};
        bool on; {std::lock_guard<std::mutex> lock(mu_); on=chat_on_;}
        sn["chat"]={{"on",on},{"pcs",c}};
        sn["focus"]=json::array();
        for (auto&f:focus_lists()) sn["focus"].push_back({{"id",f.id},{"name",f.name},{"kind",f.kind},{"target",f.target},{"apps",f.apps},{"sites",f.sites},{"mins",f.mins},{"on",f.until!=0},{"until",f.until==focus_list::FOREVER?0:f.until}});
        const auto v=polls_.list();
        sn["polls"]={{"n",v.size()},{"last",v.empty()?json():poll_json(v[0])}};
        const auto ws=works_.list(); json wo=json::array();
        for (auto&w:ws) if (w.open(now_ms())) wo.push_back(work_json(w,false));
        sn["works"]={{"n",ws.size()},{"open",wo}};
        sn["help"]=sn["incidents"]=json::array();
        for (auto&i:help_.list(false)) sn["help"].push_back(case_json(i,false));
        for (auto&i:inc_.list(false)) sn["incidents"].push_back(case_json(i,false));
      }
      json teach=json::array();
      {
        std::lock_guard<std::mutex> lock(mu_);
        sn["marks"]=json::array(); sn["templates"]=json::array();
        for (auto&b:marks_) {sn["marks"].push_back({{"id",b.id},{"name",b.name},{"kind",b.kind},{"what",b.what},{"teach",b.teach}}); if (b.teach) teach.push_back({{"id",b.id},{"name",b.name},{"kind",b.kind},{"teach",true}});}
        for (auto&x:tpls_) sn["templates"].push_back(tpl_json(x));
      }
      {lesson l; sn["lesson"]=lessons_.running(l)?lessons::say(l,false):json();}
      std::error_code ec;
      const auto sz=std::filesystem::file_size(exe_dir()+"/audit.log",ec);
      sn["sw"]=sw_.rev(); sn["shares"]=share_json();
      sn["log"]=ec?0:(uint64_t)sz;           // grows: there is something new for the timeline
      std::string pl=sn.dump(-1,' ',false,json::error_handler_t::replace);
      // teachers: without wrong passwords and removed computers, which are for the others
      json few=json::array();
      for (auto&x:na) if (x["kind"]!="login") few.push_back(x);
      sn["notices"]=few; sn["removed"]=json::array(); sn["marks"]=teach; sn.erase("incidents");
      std::string plt=sn.dump(-1,' ',false,json::error_handler_t::replace);
      std::lock_guard<std::mutex> lock(mu_);
      snap_=pl; snap_t_=plt;
    } catch (const json::exception&e) {
      log(lvl::err,std::string("JSON EXCEPTION ERROR: ")+e.what());
    }
    if (on_tick) on_tick(snp,n);
  }
}

void core::stop() {
  if (!run_) return;
  run_=false;
  if (th_.joinable()) th_.join();
  if (sched_th_.joinable()) sched_th_.join();
  if (web_th_.joinable()) web_th_.join();
  {std::lock_guard<std::mutex> lock(web_mu_); web_.stop();}
  {std::lock_guard<std::mutex> lock(mu_); alerts_.clear();}
  seen_save(); inv_.flush(now_ms(),true); wear_.save(true,now_ms()); topo_.flush(now_ms(),true); mon_.flush(now_ms(),true); note_.flush(); ai_.flush(now_ms(),true); api_keys_.flush(now_ms(),true); trend_.flush(now_ms(),true);
  if (http_) {http_->stop(); http_.reset();}
  {std::lock_guard<std::mutex> lock(mu_); remote_.clear(); terms_.clear();}
  if (wsr_) {wsr_->stop(); wsr_.reset();}
  log(lvl::info,"Server stopped");
}

static std::string pc_name(const std::string&id,bool helper);
std::string core::forget(const std::string&id) {
  bool locked=false;
  // all its network cards, for a ban later: the inventory is dropped below. "Ethernet0 00:0c:29:89:5c:34"
  std::set<std::string> hw;
  if (const json o=inv_.one(id);o.is_object()&&o["hw"].is_object()&&o["hw"].contains("macs")&&o["hw"]["macs"].is_array())
    for (auto&x:o["hw"]["macs"]) if (x.is_string()) {const std::string t=x.get<std::string>(); if (t.size()>=17&&hw.size()<8) if (const std::string m=topo::mac_of(t.substr(t.size()-17));mac_ok(m)) hw.insert(m);}
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!mah_.count(id)&&!meta_.count(id)&&!specs_.count(id)) return "unknown";
    gone_pc&g=gone_[id]; if (auto m=mah_.find(id);m!=mah_.end()) g.m=m->second;
    g.m.id=id; g.macs=hw; for (auto&x:macs_[id]) g.macs.insert(x); if (macs_[id].empty()) macs_.erase(id);
    mah_.erase(id);
    removed_.insert(id);
    auto l=lock_.find(id);                   // off the dashboard nobody could unlock it
    if (l!=lock_.end()) {locked=l->second; l->second=false;}
  }
  if (locked) send_to(id,json{{"type","control"},{"n",0},{"action","lock_off"}}.dump());
  inv_.drop(id); wear_.drop(id); topo_.drop(id); trend_.drop(id); ai_.drop(id);
  {std::lock_guard<std::mutex> lock(mu_); maint_.erase(id);}
  save_meta(); seen_save();
  push_blocks(id);
  log(lvl::info,"Removed "+id+" from the list. Its data is ignored until it is added back on the dashboard.");
  return "";
}

std::string core::restore(const std::string&id) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!removed_.erase(id)) return "unknown";
    if (auto g=gone_.find(id);g!=gone_.end()) {if (g->second.m.l_s) mah_.emplace(id,g->second.m); gone_.erase(g);}
  }
  save_meta(); seen_save();
  push_blocks(id);
  log(lvl::info,"Added "+id+" back.");
  return "";
}
// call with mu_. what the server knows of a computer by its id; its key stays, so that it can come back
void core::wipe(const std::string&id) {
  removed_.erase(id); gone_.erase(id); mah_.erase(id); meta_.erase(id); specs_.erase(id); macs_.erase(id); addr_.erase(id); hits_.erase(id); pcs_.erase(id);
  for (auto&g:groups_) g.ids.erase(std::remove(g.ids.begin(),g.ids.end(),id),g.ids.end());
}
std::string core::forget_forever(const std::string&id) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!removed_.count(id)) return "unknown";
    wipe(id);
  }
  save_meta(); seen_save(); push_blocks(id);
  log(lvl::info,"Removed "+id+" for good. It shows again if its agent connects.");
  return "";
}
std::string core::ban_pc(const std::string&id,const std::string&by,ban&b) {
  std::vector<const void*> off;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!removed_.count(id)) return "unknown";
    if (bans_.size()>=1000) return "too many";
    const gone_pc g=gone_.count(id)?gone_[id]:gone_pc{};
    b={rand_hex(8),id,meta_.count(id)?meta_[id].name:"","",{g.macs.begin(),g.macs.end()},by,now_ms(),0};
    if (b.key.empty()) return "random";
    for (auto&x:macs_[id]) if (!std::count(b.macs.begin(),b.macs.end(),x)) b.macs.push_back(x);
    // its address, unless that would shut out the server itself or another computer that is connected from there
    const std::string ip=addr_.count(id)?addr_[id]:""; bool other=ip.empty()||is_loopback(ip)||ip==net_.net_ip;
    for (auto&[k,c]:conns_) if (c.authed&&pc_name(c.id,c.helper)!=id&&(c.ip==ip||c.ip=="::ffff:"+ip)) other=true;
    if (!other) b.ip=ip;
    wipe(id); bans_.push_back(b);
    for (auto&[k,c]:conns_) if (c.authed?pc_name(c.id,c.helper)==id:!b.ip.empty()&&(c.ip==b.ip||c.ip=="::ffff:"+b.ip)) off.push_back(k);
  }
  save_meta(); seen_save();
  if (wsr_) for (auto&c:wsr_->getClients()) if (std::count(off.begin(),off.end(),(const void*)c.get())) c->close();
  log(lvl::warn,"Banned "+id+": its agent and helper are refused until the ban is lifted on the dashboard");
  return "";
}
std::string core::unban(const std::string&key,ban&b) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto i=std::find_if(bans_.begin(),bans_.end(),[&](const ban&x){return x.key==key;});
    if (key.empty()||i==bans_.end()) return "unknown";
    b=*i; bans_.erase(i);
  }
  save_meta();
  log(lvl::info,"The ban of "+b.id+" was lifted");
  return "";
}
std::vector<core::ban> core::bans() const {std::lock_guard<std::mutex> lock(mu_); return bans_;}
// an empty value is not looked at. notes the try, and tells the log once an hour
bool core::banned(const std::string&ip,const std::string&id,const std::string&mac) {
  const std::string v4=ip.rfind("::ffff:",0)==0?ip.substr(7):ip; std::string who;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto i=std::find_if(bans_.begin(),bans_.end(),[&](const ban&b){return (!v4.empty()&&b.ip==v4)||(!id.empty()&&b.id==id)||(!mac.empty()&&std::count(b.macs.begin(),b.macs.end(),mac));});
    if (i==bans_.end()) return false;
    const int64_t n=now_ms(); if (n-i->tried>3600000) who=i->id;
    i->tried=n;
  }
  if (!who.empty()&&auth_) auth_->audit(ip,"banned computer refused: "+who+(id.empty()||id==who?"":" (as "+id+")"));
  return true;
}
// ---------- the computers of before the last start (seen.json) ----------
// so that those that are off are still there after the server was restarted. {"pcs":{"<id>":{...}},"gone":{"<id>":{...,"macs":[]}}}
void core::seen_save() {
  const auto one=[](const mah&m,const spec&s){return json{{"ip",m.ip},{"os",m.os},{"cpu",m.cpu},{"ram",m.ram},{"disk",m.disk},{"at",m.l_s},{"model",s.cpu_model},{"cores",s.cores},{"ram_mb",s.ram_tot_mb},
    {"can",{s.remote,s.input,s.block,s.draw}},{"focus",s.focus}};};
  json j={{"pcs",json::object()},{"gone",json::object()}};
  std::lock_guard<std::mutex> file(seen_mu_);
  {
    std::lock_guard<std::mutex> lock(mu_);
    const auto sp=[&](const std::string&id){auto i=specs_.find(id); return i==specs_.end()?spec{}:i->second;};
    for (auto&[id,m]:mah_) j["pcs"][id]=one(m,sp(id));
    for (auto&[id,g]:gone_) {j["gone"][id]=one(g.m,sp(id)); j["gone"][id]["macs"]=g.macs;}
  }
  const std::string p=exe_dir()+"/seen.json",tmp=p+".tmp";
  {std::ofstream f(tmp,std::ios::binary|std::ios::trunc); f<<j.dump(-1,' ',false,json::error_handler_t::replace); f.close(); if (!f) {log(lvl::err,"Cannot write "+tmp); return;}}
  if (!replace_file(tmp,p)) log(lvl::err,"Cannot replace "+p);
}
void core::seen_load() {
  const std::string p=exe_dir()+"/seen.json"; std::error_code ec; const int64_t most=now_ms()-31000;      // offline until it reports
  if (!std::filesystem::exists(p,ec)) {
    // from before there was this file: those whose network card is known
    std::vector<std::string> v; {std::lock_guard<std::mutex> lock(mu_); for (auto&[id,a]:macs_) if (!a.empty()&&!removed_.count(id)&&!mah_.count(id)) v.push_back(id);}
    for (auto&id:v) {
      const int64_t at=topo_.at(id); std::lock_guard<std::mutex> lock(mu_); mah&m=mah_[id]; m.id=id; if (auto a=addr_.find(id);a!=addr_.end()) m.ip=a->second; m.l_s=at?std::min(at,most):most;
    }
    return;
  }
  const json j=json::parse(read_f(p),nullptr,false);
  if (!j.is_object()) {log(lvl::warn,"seen.json is not valid JSON, ignoring it"); return;}
  std::lock_guard<std::mutex> lock(mu_);
  for (const char*k:{"pcs","gone"}) if (j.contains(k)&&j[k].is_object()) for (auto&[id,x]:j[k].items()) {
    try {
      const bool gone=k[0]=='g'; if (!history::safe_id(id)||gone!=(removed_.count(id)>0)||mah_.count(id)) continue;
      mah m; m.id=id; m.ip=x.at("ip"); m.os=x.at("os"); m.cpu=x.at("cpu"); m.ram=x.at("ram"); m.disk=x.at("disk"); m.l_s=std::min(x.at("at").get<int64_t>(),most);
      const json&c=x.at("can"); spec s{x.at("model"),x.at("cores"),x.at("ram_mb"),c.at(0),c.at(1),c.at(2),c.at(3),x.at("focus")};
      if (gone) {gone_pc g; g.m=m; for (auto&y:x.at("macs")) if (mac_ok(y.get<std::string>())) g.macs.insert(y.get<std::string>()); gone_[id]=g;}
      else mah_[id]=m;
      if (!s.cpu_model.empty()) specs_.emplace(id,s);
    } catch (const json::exception&) {}      // a damaged one is left out
  }
}

std::string core::set_meta(const std::string&id,const std::string&name,const std::string&desc) {
  // bytes: 40 thai characters are 120 bytes in utf-8, 200 are 600
  if (name.size()>120||desc.size()>600) return "too long";
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!mah_.count(id)&&!meta_.count(id)&&!specs_.count(id)&&!removed_.count(id)) return "unknown";
    if (name.empty()&&desc.empty()) meta_.erase(id);
    else meta_[id]={name,desc};
  }
  save_meta();
  return "";
}

std::vector<core::removed_pc> core::removed() const {
  std::lock_guard<std::mutex> lock(mu_);
  std::vector<removed_pc> v;
  for (auto&id:removed_) {
    auto it=meta_.find(id);
    auto g=gone_.find(id);
    v.push_back({id,it==meta_.end()?std::string():it->second.name,g==gone_.end()?0:g->second.m.l_s});
  }
  return v;
}

bool core::is_local(const std::string&ip) const {
  if (is_loopback(ip)) return true;
  std::lock_guard<std::mutex> lock(mu_);
  return !net_.net_ip.empty()&&(ip==net_.net_ip||ip=="::ffff:"+net_.net_ip);
}

std::vector<core::pc_group> core::groups() const {
  std::lock_guard<std::mutex> lock(mu_);
  return groups_;
}
std::string core::set_group(std::string&id,const std::string&name,const std::vector<std::string>&ids) {
  if (name.empty()) return "no name";
  if (name.size()>120) return "too long";                // bytes, as in set_meta
  {
    std::lock_guard<std::mutex> lock(mu_);
    pc_group*g=nullptr;
    for (auto&x:groups_) {
      if (x.id==id) g=&x;
      else if (x.name==name) return "name taken";
    }
    if (!id.empty()&&!g) return "unknown";
    // only computers the server knows; one that was in it already stays
    std::set<std::string> was,in;
    if (g) was.insert(g->ids.begin(),g->ids.end());
    for (auto&x:ids)
      if (mah_.count(x)||meta_.count(x)||specs_.count(x)||removed_.count(x)||was.count(x)) in.insert(x);
    if (!g) {
      if (groups_.size()>=50) return "too many";
      int n=0;
      for (auto&x:groups_) n=std::max(n,std::atoi(x.id.c_str()+1));
      id="g"+std::to_string(n+1);
      groups_.push_back({id,"",{}});
      g=&groups_.back();
    }
    g->name=name;
    g->ids.assign(in.begin(),in.end());
  }
  save_meta();
  push_blocks();
  return "";
}
// ---------- blocked programs ----------
std::vector<core::blocklist> core::blocklists() const {
  std::lock_guard<std::mutex> lock(mu_);
  return blocks_;
}
std::string core::set_blocklist(blocklist&b,std::string&bad) {
  if (b.name.empty()) return "no name";
  if (b.name.size()>120) return "too long";
  if (b.kind=="all") b.target.clear();
  else if (b.kind!="pc"&&b.kind!="group") return "unknown target";
  std::vector<std::string> v;
  for (auto&a:b.apps) {
    const std::string n=apps::norm(a);
    if (n.empty()) continue;
    const std::string why=apps::bad_rule(n);
    if (!why.empty()) {bad=n.substr(0,apps::MAX_NAME); return why;}
    if (std::find(v.begin(),v.end(),n)==v.end()) v.push_back(n);
  }
  std::vector<std::string> w;
  for (auto&a:b.sites) {
    const std::string n=sites::norm(a);
    if (n.empty()) continue;
    const std::string why=sites::bad_rule(n);
    if (!why.empty()) {bad=n.substr(0,apps::MAX_NAME); return why;}
    if (std::find(w.begin(),w.end(),n)==w.end()) w.push_back(n);
  }
  if (v.empty()&&w.empty()) return "no apps";
  if (v.size()>apps::MAX_LIST||w.size()>sites::MAX_LIST) return "too many";
  b.apps=std::move(v); b.sites=std::move(w);
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (b.kind=="pc"&&!mah_.count(b.target)&&!meta_.count(b.target)&&!specs_.count(b.target)) return "unknown target";
    if (b.kind=="group"&&std::none_of(groups_.begin(),groups_.end(),[&](const pc_group&g){return g.id==b.target;})) return "unknown target";
    if (b.id.empty()) {
      if (blocks_.size()>=50) return "too many";
      int n=0;
      for (auto&x:blocks_) n=std::max(n,std::atoi(x.id.c_str()+1));
      b.id="b"+std::to_string(n+1);
      blocks_.push_back(b);
    } else {
      auto it=std::find_if(blocks_.begin(),blocks_.end(),[&](const blocklist&x){return x.id==b.id;});
      if (it==blocks_.end()) return "unknown";
      *it=b;
    }
  }
  save_meta();
  push_blocks();
  return "";
}
std::string core::drop_blocklist(const std::string&id) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=std::find_if(blocks_.begin(),blocks_.end(),[&](const blocklist&x){return x.id==id;});
    if (it==blocks_.end()) return "unknown";
    blocks_.erase(it);
  }
  save_meta();
  push_blocks();
  return "";
}
void core::push_blocks(const std::string&only) {
  std::lock_guard<std::mutex> one(push_mu_);   // the newest list must also arrive last
  struct dest {std::shared_ptr<ix::WebSocket> ws; std::string id,ip;};
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  std::vector<dest> to;
  std::vector<blocklist> bl; std::vector<pc_group> gr; std::set<std::string> gone;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it!=conns_.end()&&it->second.authed&&it->second.blocks&&(only.empty()||it->second.id==only)) to.push_back({c,it->second.id,it->second.ip});
    }
    bl=blocks_; gr=groups_; gone=removed_;
  }
  for (auto&d:to) {
    const bool own=is_local(d.ip);           // as with schedules: groups leave the server's computer out
    std::set<std::string> v;
    for (auto&b:bl) {
      if (!b.on||gone.count(d.id)) continue;
      bool in=b.kind=="pc"?b.target==d.id:b.kind=="all"&&!own;
      if (b.kind=="group"&&!own) for (auto&g:gr) if (g.id==b.target) in=std::count(g.ids.begin(),g.ids.end(),d.id)>0;
      if (in) v.insert(b.apps.begin(),b.apps.end());
    }
    d.ws->send(json{{"type","block"},{"apps",v}}.dump(-1,' ',false,json::error_handler_t::replace));
  }
}

// ---------- focus mode ----------
std::vector<core::focus_list> core::focus_lists() const {std::lock_guard<std::mutex> lock(mu_); return focus_;}
static std::string clean_focus(core::focus_list&f,std::string&bad) {
  std::vector<std::string> v,w;
  for (auto&a:f.apps) {
    const std::string n=apps::norm(a);
    if (n.empty()) continue;
    const std::string why=apps::bad_rule(n);
    if (!why.empty()&&why!="system") {bad=n.substr(0,apps::MAX_NAME); return why;}
    if (std::find(v.begin(),v.end(),n)==v.end()) v.push_back(n);
  }
  for (auto&a:f.sites) {
    const std::string n=sites::norm(a);
    if (n.empty()) continue;
    const std::string why=sites::bad_rule(n);
    if (!why.empty()) {bad=n.substr(0,apps::MAX_NAME); return why;}
    if (std::find(w.begin(),w.end(),n)==w.end()) w.push_back(n);
  }
  if (v.empty()&&w.empty()) return "no apps";
  if (v.size()>apps::MAX_LIST||w.size()>sites::MAX_LIST) return "too many";
  f.apps=std::move(v); f.sites=std::move(w);
  return "";
}
std::string core::set_focus(focus_list&f,std::string&bad) {
  if (f.name.empty()) return "no name";
  if (f.name.size()>120) return "too long";
  if (f.kind=="all") f.target.clear();
  else if (f.kind!="pc"&&f.kind!="group") return "unknown target";
  if (f.mins<0||f.mins>focus_list::MOST) return "bad time";
  const std::string why=clean_focus(f,bad);
  if (!why.empty()) return why;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (f.kind=="pc"&&!mah_.count(f.target)&&!meta_.count(f.target)&&!specs_.count(f.target)) return "unknown target";
    if (f.kind=="group"&&std::none_of(groups_.begin(),groups_.end(),[&](const pc_group&g){return g.id==f.target;})) return "unknown target";
    if (f.id.empty()) {
      if (focus_.size()>=50) return "too many";
      int n=0;
      for (auto&x:focus_) n=std::max(n,std::atoi(x.id.c_str()+1));
      f.id="f"+std::to_string(n+1); f.until=0;
      focus_.push_back(f);
    } else {
      auto it=std::find_if(focus_.begin(),focus_.end(),[&](const focus_list&x){return x.id==f.id;});
      if (it==focus_.end()) return "unknown";
      f.until=it->until; *it=f;
    }
  }
  save_meta(); push_focus();
  return "";
}
std::string core::run_focus(const std::string&id,int mins,bool on,focus_list&f) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=std::find_if(focus_.begin(),focus_.end(),[&](const focus_list&x){return x.id==id;});
    if (it==focus_.end()) return "unknown";
    if (on) it->mins=mins;
    it->until=!on?0:mins?now_ms()+mins*60000ll:focus_list::FOREVER;
    f=*it;
  }
  save_meta(); push_focus();
  return "";
}
std::string core::drop_focus(const std::string&id) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=std::find_if(focus_.begin(),focus_.end(),[&](const focus_list&x){return x.id==id;});
    if (it==focus_.end()) return "unknown";
    focus_.erase(it);
  }
  save_meta(); push_focus();
  return "";
}
core::focus_now core::focus_for(const std::vector<std::string>&ids,bool own) const {
  focus_now r;
  for (auto&f:focus_) {
    if (!f.until) continue;
    bool in=f.kind=="all"&&!own;             // groups leave the server's computer out, as with block lists
    for (auto&id:ids) {
      if (f.kind=="pc") in=in||f.target==id;
      if (f.kind=="group"&&!own) for (auto&g:groups_) in=in||(g.id==f.target&&std::count(g.ids.begin(),g.ids.end(),id));
    }
    if (!in) continue;
    r.on=true; r.until=std::max(r.until,f.until);
    if (!f.apps.empty()) {r.by_app=true; r.apps.insert(f.apps.begin(),f.apps.end());}
    if (!f.sites.empty()) {r.by_site=true; r.sites.insert(f.sites.begin(),f.sites.end());}
  }
  return r;
}
void core::push_focus(const std::string&only) {
  std::lock_guard<std::mutex> one(push_mu_);
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  struct dest {std::shared_ptr<ix::WebSocket> ws; std::string id,ip;};
  std::vector<dest> to;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it!=conns_.end()&&it->second.authed&&it->second.focus&&(only.empty()||it->second.id==only)) to.push_back({c,it->second.id,it->second.ip});
    }
  }
  for (auto&d:to) {
    const bool own=is_local(d.ip);           // takes mu_ itself
    json m={{"type","focus"}};
    {
      std::lock_guard<std::mutex> lock(mu_);
      const focus_now f=removed_.count(d.id)?focus_now{}:focus_for({d.id},own);
      m["on"]=f.on;
      if (f.on) {m["apps"]=f.apps; m["sites"]=web_on_?f.sites:std::set<std::string>{}; m["until"]=f.until==focus_list::FOREVER?0:f.until;}
    }
    d.ws->send(m.dump(-1,' ',false,json::error_handler_t::replace));
  }
}

// ---------- windows computers and the website filter ----------
void core::web_head(const std::string&id,const json&j) {
  auto is=[&](const char*k){return j.contains(k)&&j[k]==true;};
  std::lock_guard<std::mutex> lock(mu_);
  if (!j.is_object()||!j.contains("why")||!j["why"].is_string()) {websets_.erase(id); return;}
  if (removed_.count(id)) return;
  webset w;
  w.why=j["why"].get<std::string>().substr(0,100); w.on=is("on"); w.guard=is("guard"); w.has=is("has");
  websets_[id]=w;
}
int core::push_webset(const std::vector<std::string>&ids,bool again,bool retry) {
  {std::lock_guard<std::mutex> lock(web_mu_); if (!web_.running()) return 0;}   // the script asks it first
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  int n=0;
  for (const auto&c:all) {
    std::string id,ip;
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto it=conns_.find(c.get());
      if (it==conns_.end()||!it->second.authed||it->second.helper) continue;
      id=it->second.id; ip=it->second.ip;
    }
    if ((!ids.empty()&&!std::count(ids.begin(),ids.end(),id))||is_local(ip)) continue;
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto w=websets_.find(id);
      if (w==websets_.end()||removed_.count(id)||!w->second.why.empty()||(w->second.since&&now_ms()-w->second.since<240000)) continue;
      // by itself: once for each connection, and only what is missing
      if (!again&&((w->second.tried&&!retry)||(w->second.on&&(w->second.guard||!w->second.has)))) continue;
      w->second.tried=true; w->second.since=now_ms(); w->second.failed.clear();
    }
    c->send(json{{"type","web_setup"},{"http",http_port}}.dump());
    n++;
  }
  return n;
}

void core::push_autostart(const std::string&only) {
  const std::string m=json{{"type","autostart"},{"on",autostart_.load()}}.dump();
  std::vector<std::shared_ptr<ix::WebSocket>> all,to;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it!=conns_.end()&&it->second.authed&&!it->second.helper&&it->second.autostart&&(only.empty()||it->second.id==only)&&!removed_.count(it->second.id)) to.push_back(c);
    }
  }
  for (auto&c:to) c->send(m);
}

// ---------- files for the computers ----------
static std::string size_say(uint64_t n) {
  char b[40];
  if (n<1024) std::snprintf(b,sizeof b,"%d bytes",(int)n);
  else if (n<1024*1024) std::snprintf(b,sizeof b,"%.0f KB",(double)n/1024);
  else std::snprintf(b,sizeof b,"%.1f MB",(double)n/1024/1024);
  return b;
}
void core::push_files(const std::vector<std::string>&ids) {
  const std::set<std::string> want(ids.begin(),ids.end());
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  struct dest {std::shared_ptr<ix::WebSocket> ws; std::string id; int files; bool full;};
  auto pc_of=[](const conn&c){return c.helper?c.id.substr(0,c.id.size()-hp::key_id("").size()):c.id;};
  std::vector<dest> to;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it!=conns_.end()&&it->second.authed&&it->second.files) {
        const std::string pc=pc_of(it->second);
        if (want.count(pc)&&!removed_.count(pc)) to.push_back({c,pc,it->second.files,it->second.helper});
      }
    }
  }
  for (auto&d:to) {
    json l=json::array();
    for (auto&o:out_.offers(d.id,d.full)) {
      if (d.files==2) file_ended(d.id,d.full,o.id,"the agent is too old");
      else {
        l.push_back({{"f",o.id},{"name",o.name},{"size",o.size},{"sha",o.sha}});
        if (!o.dir.empty()) l.back()["dir"]=o.dir;
      }
    }
    if (d.files==1) d.ws->send(json{{"type","files"},{"list",l}}.dump(-1,' ',false,json::error_handler_t::replace));
  }
}
void core::file_ended(const std::string&id,bool full,const std::string&f,const std::string&why) {
  outbox::file r;
  if (out_.ended(id,full,f,why,r)) file_result(r);
}
void core::file_result(const outbox::file&f) {
  size_t ok=0; std::string bad;
  for (auto&[id,t]:f.to) if (t.st==1) ok++; else if (t.st==2&&bad.size()<2000) bad+="; "+id+": "+t.why;
  const std::string s="file \""+f.name+"\" to "+f.who+": "+std::to_string(ok)+" of "+std::to_string(f.to.size())+" have it"+(f.off?", cancelled":"")+bad;
  if (auth_) auth_->audit("server",s);
  log(ok==f.to.size()?lvl::info:lvl::warn,s);
}

// ---------- student messages ----------
void core::push_desk(const std::string&only) {
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  struct one {std::shared_ptr<ix::WebSocket> ws; std::string id; bool asked; json works;};
  std::vector<one> to;
  bool on;
  question p; const bool up=polls_.last(p)&&p.live(now_ms());
  auto wl=works_.list();
  wl.erase(std::remove_if(wl.begin(),wl.end(),[](const works::work&w){return !w.open(now_ms());}),wl.end());
  auto mine=[&](const std::string&id) {      // with mu_
    json a=json::array();
    for (auto&w:wl) if (in_to(w.kind,w.target,id)) {
      json f=json::array();
      for (auto&x:w.files) if (x.pc==id) f.push_back({{"student",x.student},{"name",x.name},{"size",x.size},{"at",x.at},{"late",x.late}});
      a.push_back({{"id",w.id},{"title",w.title},{"text",w.text},{"at",w.at},{"due",w.due},{"hard",w.hard},{"files",f}});
    }
    return a;
  };
  {
    std::lock_guard<std::mutex> lock(mu_);
    on=chat_on_;
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it!=conns_.end()&&it->second.authed&&it->second.desk&&(only.empty()||it->second.id==only)&&!removed_.count(it->second.id)) to.push_back({c,it->second.id,up&&it->second.poll&&in_poll(p,it->second.id),it->second.work?mine(it->second.id):json::array()});
    }
  }
  const auto sums=on?chat_.sums():std::map<std::string,chat::info>();
  const auto queue=on?help_.list(false):std::vector<cases::item>();
  for (auto&[ws,id,asked,works]:to) {
    json m={{"type","desk"},{"on",on||asked||!works.empty()},{"chat",on},{"works",works}};
    if (asked) {
      auto mine=p.votes.find(id);
      m["poll"]={{"id",p.id},{"q",p.q},{"opts",p.opts},{"open",!p.ended},{"mine",mine==p.votes.end()?-1:mine->second}};
      if (p.ended) m["poll"]["sums"]=p.sums();
    }
    if (on) {
      auto s=sums.find(id);
      const auto v=chat_.get(id);
      json l=json::array();
      for (size_t i=v.size()>50?v.size()-50:0;i<v.size();i++) {
        l.push_back({{"n",v[i].n},{"at",v[i].at},{"me",v[i].who.empty()}});
        if (v[i].f.empty()) l.back()["text"]=v[i].text; else l.back()["name"]=v[i].name;
      }
      m["msgs"]=l; m["hand"]=s!=sums.end()&&s->second.hand!=0;
      int before=0;
      for (auto&i:queue) {
        if (i.key==id) {m["help"]={{"st",i.st},{"owner",i.owner},{"text",i.text},{"before",before}}; break;}
        before+=i.st=="wait";
      }
    }
    ws->send(m.dump(-1,' ',false,json::error_handler_t::replace));
  }
}
void core::chat_msg(ix::WebSocket&ws,const std::string&ip,const std::string&type,const json&j) {
  if (!j.contains("n")||!j["n"].is_number_unsigned()) return;
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  std::string id,why; json a={{"type","ask_ack"},{"n",j["n"]}};
  const int64_t n=now_ms();
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()||!it->second.authed||it->second.helper) return;
    conn&c=it->second; id=c.id;
    if (n-c.ask_at>60000) {c.ask_at=n; c.asks=0;}
    if (!chat_on_||removed_.count(id)) why="off";
    else if (++c.asks>20) why="too many";    // nobody can fill the teacher's list
  }
  if (why.empty()&&type=="hand") {
    const bool up=j.contains("on")&&j["on"]==true;
    if (chat_.hand(id,up,n)&&up) {auth_->audit(ip,"hand raised by "+id); note("hand",id,""); lessons_.hand(id);}
    if (up) {
      cases::item i; std::string no; i.key=id; i.pcs={id}; i.text=clean_message(str("text"),no,200); std::replace(i.text.begin(),i.text.end(),'\n',' ');
      if (!no.empty()) i.text.clear();
      if (help_.add(i,n)=="full") {chat_.hand(id,false,n); why="too many";}
      push_desk("");                         // the place in the queue
    } else help_end(id,"","gone");
  } else if (why.empty()&&type=="ask") {
    const std::string text=clean_message(str("text"),why);
    if (why.empty()) {
      chat_.add(id,"",text,n);
      auth_->audit(ip,"message from "+id+": "+text);
      size_t k=std::min<size_t>(text.size(),200);
      while (k<text.size()&&k&&((unsigned char)text[k]&0xC0)==0x80) k--;       // no character cut in half
      note("ask",id,text.substr(0,k)+(k<text.size()?"...":""));
    }
  } else if (why.empty()) {
    std::string f;
    why=j.contains("size")&&j["size"].is_number_unsigned()?chat_.begin(id,str("name"),j["size"].get<uint64_t>(),n,f):"size";
    a["f"]=f;
  }
  a["ok"]=why.empty();
  if (!why.empty()) a["why"]=why;
  ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));
  if (why.empty()&&type!="ask_file") push_desk(id);
}
void core::lesson_tick(const std::map<std::string,bool>&up) {
  lesson l;
  if (!lessons_.running(l)) return;
  std::vector<std::string> ids; std::string who;
  std::map<std::string,bool> here;
  if (pick(l.kind,l.target,ids,who)) for (auto&id:ids) {const auto i=up.find(id); here[id]=i!=up.end()&&i->second;}   // a group that was deleted: nobody more
  if (lessons_.tick(now_ms(),here)) lesson_end("server");
}
void core::lesson_end(const std::string&by) {
  lesson l; question p;
  if (!lessons_.running(l)) return;
  if (polls_.last(p)&&!p.ended&&p.at>=l.start) lessons_.poll(now_ms(),p.q,p.opts,p.sums());      // still open: as it is now
  {
    json a=json::array(); works::work x;
    for (auto&w:works_.list()) if (w.lesson==l.id) {
      if (w.open(now_ms())&&works_.close(w.id,true,now_ms(),x)) auth_->audit(by,"assignment \""+w.title+"\" closed with its class session");
      json f=json::array();
      for (auto&y:w.files) f.push_back({{"pc",y.pc},{"student",y.student},{"name",y.name},{"size",y.size},{"at",y.at},{"late",y.late}});
      a.push_back({{"title",w.title},{"at",w.at},{"due",w.due},{"files",f},{"missing",work_missing(w)}});
    }
    if (!a.empty()) {lessons_.works(a); push_desk("");}
  }
  if (lessons_.end(now_ms(),l)) {
    auth_->audit(by,"class session \""+l.name+"\" ended");
    if (l.undo.is_object()) tpl_undo(l.undo);
  }
}
void core::help_end(const std::string&pc,const std::string&by,const char*st) {
  const std::string to=st; cases::item o;
  for (auto&i:help_.list(false)) if (pc.empty()||i.key==pc) help_.set(i.id,by,0,&to,nullptr,nullptr,now_ms(),o);
  if (pc.empty()) chat_.lower_all(); else chat_.hand(pc,false,0);
  if (!pc.empty()) push_desk("");
}
int core::pick_some(const json&j,std::vector<std::string>&ids,std::string&to) const {
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  ids.clear(); to.clear();
  if (j.contains("ids")&&j["ids"].is_array()&&j["ids"].size()<=2000) {
    std::set<std::string> in; for (auto&x:j["ids"]) if (x.is_string()) in.insert(x.get<std::string>());
    std::vector<std::string> every; std::string all; pick("all","",every,all,true);
    for (auto&x:every) if (in.count(x)) {ids.push_back(x); if (ids.size()<=20) to+=(to.empty()?"":", ")+x;}
    if (ids.size()>20) to+=" and "+std::to_string(ids.size()-20)+" more";
  } else {
    const std::string pc=str("pc").empty()?str("id"):str("pc"),g=str("group"); const bool all=j.contains("all")&&j["all"]==true;
    if (pc.empty()&&g.empty()&&!all) return 400;
    if (!pick(!pc.empty()?"pc":all?"all":"group",!pc.empty()?pc:g,ids,to)) return 404;
    if (!pc.empty()) {std::lock_guard<std::mutex> lock(mu_); if (!mah_.count(pc)||removed_.count(pc)) return 404;}
  }
  return ids.empty()?404:0;
}
json core::comply_json() {
  std::map<std::string,std::string> os;
  for (auto&m:machines()) os[m.id]=m.os;
  json out=json::array(); const json cat=sw_.say()["items"];
  for (auto&r:comply_.list()) {
    std::vector<std::string> ids,all; std::string to;
    const bool known=pick(r.group.empty()?"all":"group",r.group,all,to,true);
    for (auto&i:all) if (os.count(i)&&(r.os.empty()||os[i]==r.os)) ids.push_back(i);
    const auto h=inv_.has(r.match,ids,comply::cmp);
    std::map<std::string,std::string> top;                 // the newest one of each system: their versions are not the same
    if (r.min=="latest") for (auto&[id,x]:h) if (x.first==2&&(!top.count(os[id])||comply::cmp(top[os[id]],x.second)<0)) top[os[id]]=x.second;
    json miss=json::array(),old=json::array(),odd=json::array(),un=json::array(); int ok=0;
    for (auto&[id,x]:h) {
      const std::string min=r.min=="latest"?top[os[id]]:r.min;
      if (x.first==0) un.push_back(id);
      else if (x.first==1) miss.push_back(id);
      else if (!r.min.empty()&&!comply::has_number(x.second)) odd.push_back(id);
      else if (!r.min.empty()&&comply::cmp(x.second,min)<0) old.push_back({{"id",id},{"ver",x.second},{"min",min}});
      else ok++;
    }
    std::string item;
    for (auto&c:cat) {
      const auto low=[](std::string s){for (char&c:s) if (c>='A'&&c<='Z') c=(char)(c+32); return s;};
      const std::string m=low(c.value("match","")),n=low(c.value("name","")),w=low(r.match);
      if (item.empty()&&!w.empty()&&(n==w||m==w||n==low(r.name))) item=c.value("id","");
    }
    out.push_back({{"id",r.id},{"name",r.name},{"match",r.match},{"min",r.min},{"os",r.os},{"group",r.group},{"known",known},{"n",ids.size()},{"ok",ok},{"miss",miss},{"old",old},{"odd",odd},{"unknown",un},{"item",item}});
  }
  return out;
}
void core::dev_push(const std::string&pc) {
  json a,h; std::vector<std::pair<std::shared_ptr<ix::WebSocket>,bool>> to; const auto all=wsr_?wsr_->getClients():std::set<std::shared_ptr<ix::WebSocket>>();
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto d=dev_.find(pc); if (d==dev_.end()) return;
    const dev_t&x=d->second;
    a={{"type","periph"},{"mic",x.mic},{"undo",x.mic&&x.a_did}}; h={{"type","periph"},{"mic",x.mic},{"cam",x.cam},{"usb",x.usb}};
    for (const auto&c:all) if (auto i=conns_.find(c.get());i!=conns_.end()&&i->second.authed&&i->second.periph) {
      if (i->second.id==pc) {if (!x.mic||x.a_did) to.push_back({c,false});}
      else if (i->second.id==hp::key_id(pc)) {if (!(x.mic&&x.cam&&x.usb)||x.h_did) to.push_back({c,true});}
    }
  }
  for (auto&[c,helper]:to) c->send((helper?h:a).dump());
}
void core::dev_said(const std::string&pc,bool helper,const json&j) {
  bool save=false; json k=json::object();
  auto take=[&](const char*n,const json&x){if (x.is_object()&&x.contains("on")&&x["on"].is_boolean()&&x.contains("why")&&x["why"].is_string()) k[n]={{"on",x["on"]},{"why",x["why"].get<std::string>().substr(0,120)}};};
  if (helper) {for (const char*n:{"mic","cam","usb"}) if (j.contains(n)) take(n,j[n]);}
  else if (j.contains("mic")&&j.contains("why")) take("mic",{{"on",j["mic"]},{"why",j["why"]}});
  if (k.empty()) return;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto d=dev_.find(pc); if (d==dev_.end()) return;
    dev_t&x=d->second; (helper?x.h:x.a)=k; bool&did=helper?x.h_did:x.a_did;
    bool off=false,bad=false; for (auto&[n,y]:k.items()) {off=off||y["on"]==false; bad=bad||y["why"]!="";}
    const bool now=off||(did&&bad);                        // it could not be undone: told again next time
    if (did!=now) {did=now; save=true;}
    if (x.mic&&x.cam&&x.usb&&!x.a_did&&!x.h_did) {dev_.erase(d); save=true;}
  }
  if (save) save_meta();
}
json core::dev_json(const std::string&pc) const {
  auto d=dev_.find(pc); if (d==dev_.end()) return json();
  const dev_t&x=d->second; if (x.mic&&x.cam&&x.usb) return json();
  bool agent=false,helper=false,newer=false; for (auto&[k,c]:conns_) if (c.authed) {if (c.id==pc) {agent=true; newer=c.periph;} else if (c.id==hp::key_id(pc)) helper=c.periph;}
  json r=json::object();
  // "": it is off. "wait": not there yet, or no answer yet
  auto said=[](const json&s,const char*n)->std::string{return s.is_object()&&s.contains(n)&&s[n]["on"]==false?s[n]["why"].get<std::string>():"wait";};
  if (!x.mic) {
    const std::string a=agent?newer?said(x.a,"mic"):"old":"wait",h=helper?said(x.h,"mic"):"wait";
    r["mic"]={{"why",a==""||h==""?"":a},{"sure",h==""}};  // sure: the student cannot turn it on again
  }
  for (const char*n:{"cam","usb"}) if (!(n[0]=='c'?x.cam:x.usb)) r[n]={{"why",helper?said(x.h,n):agent?"helper":"wait"},{"sure",true}};
  return r;
}
void core::shot_ask() {
  const auto w=shots_.next(now_ms());
  if (w.empty()||!wsr_) return;
  std::map<std::string,std::shared_ptr<ix::WebSocket>> on; std::map<std::string,std::string> no;
  const auto all=wsr_->getClients();
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) if (auto it=conns_.find(c.get());it!=conns_.end()&&it->second.authed&&!it->second.helper) {
      const conn&x=it->second;
      if (noview_.count(x.id)) no[x.id]="no-view"; else if (!x.shot) no[x.id]="old"; else on[x.id]=c;
    }
  }
  bool again=false;
  for (auto&x:w) {
    if (auto i=on.find(x.pc);i!=on.end()) {i->second->send(json{{"type","shot"},{"n",x.n},{"tell",x.tell}}.dump()); continue;}
    auto i=no.find(x.pc);
    shots_.came(x.n,x.pc,"",i==no.end()?"offline":i->second,now_ms()); again=true;
  }
  if (again) shot_ask();                     // these took no time
}
std::vector<std::string> core::work_missing(const works::work&w) const {
  std::vector<std::string> ids,r; std::string who;
  pick(w.kind,w.target,ids,who);             // a group that was deleted: nobody
  for (auto&id:ids) if (std::none_of(w.files.begin(),w.files.end(),[&](const works::file&x){return x.pc==id;})) r.push_back(id);
  return r;
}
json core::work_json(const works::work&w,bool all) {
  std::set<std::string> got; int late=0;
  for (auto&x:w.files) {got.insert(x.pc); late+=x.late;}
  const auto miss=work_missing(w);
  json j={{"id",w.id},{"title",w.title},{"text",w.text},{"kind",w.kind},{"target",w.target},{"to",w.to},{"by",w.by},{"lesson",w.lesson},{"at",w.at},{"due",w.due},{"hard",w.hard},{"ended",w.ended},
    {"open",w.open(now_ms())},{"got",got.size()},{"of",got.size()+miss.size()},{"n",w.files.size()},{"late",late}};
  if (!all) return j;
  j["files"]=json::array();
  for (auto&x:w.files) j["files"].push_back({{"f",x.f},{"pc",x.pc},{"student",x.student},{"name",x.name},{"size",x.size},{"at",x.at},{"late",x.late}});
  j["missing"]=miss; j["old"]=j["off"]=json::array();      // old: their agent does not know assignments, or runs with --no-control
  std::lock_guard<std::mutex> lock(mu_);
  for (auto&id:miss) {
    bool on=false,can=false;
    for (auto&[c,x]:conns_) if (x.authed&&!x.helper&&x.id==id) {on=true; can=x.work;}
    if (!on) j["off"].push_back(id); else if (!can) j["old"].push_back(id);
  }
  return j;
}
void core::work_msg(ix::WebSocket&ws,const json&j) {
  if (!j.contains("n")||!j["n"].is_number_unsigned()) return;
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  std::string id,why,f; const int64_t n=now_ms();
  works::work w; const bool any=works_.get(str("w"),w);
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()||!it->second.authed||it->second.helper) return;
    conn&c=it->second; id=c.id;
    if (n-c.ask_at>60000) {c.ask_at=n; c.asks=0;}
    if (!any||!w.open(n)||removed_.count(id)||!in_to(w.kind,w.target,id)) why="work closed";
    else if (++c.asks>30) why="too many";
  }
  // the name becomes part of a file's name later
  std::string bad,student=clean_message(str("student"),bad,60);
  for (char&c:student) if (c=='\n') c=' '; else if (c=='/'||c=='\\') c='_';
  if (bad.empty()) student=fp::safe_name(student);
  if (why.empty()&&(!bad.empty()||student.empty())) why="student";
  if (why.empty()) why=j.contains("size")&&j["size"].is_number_unsigned()?works_.begin(w.id,id,student,str("name"),j["size"].get<uint64_t>(),n,f):"size";
  json a={{"type","ask_ack"},{"n",j["n"]},{"ok",why.empty()},{"f",f}};
  if (!why.empty()) a["why"]=why;
  ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));
}
bool core::in_to(const std::string&kind,const std::string&target,const std::string&id) const {
  if (kind=="all") return true;
  if (kind=="pc") return target==id;
  for (auto&g:groups_) if (g.id==target) return std::find(g.ids.begin(),g.ids.end(),id)!=g.ids.end();
  return false;
}
json core::poll_json(const question&p) {
  json w=json::array(),o=json::array();
  if (!p.ended) {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&[c,x]:conns_) if (x.authed&&!x.helper&&!removed_.count(x.id)&&!p.votes.count(x.id)&&in_poll(p,x.id)) (x.poll?w:o).push_back(x.id);
  }
  // wait: no answer yet. old: cannot be asked, their agent is from before this or runs with --no-control
  return {{"id",p.id},{"q",p.q},{"opts",p.opts},{"kind",p.kind},{"target",p.target},{"to",p.to},{"by",p.by},{"at",p.at},{"ended",p.ended},{"show",p.show},{"sums",p.sums()},{"votes",p.votes},{"wait",w},{"old",o}};
}
void core::poll_vote(ix::WebSocket&ws,const json&j) {
  if (!j.contains("n")||!j["n"].is_number_unsigned()) return;
  std::string id,why; const int64_t n=now_ms();
  question p; const bool any=polls_.last(p);
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()||!it->second.authed||it->second.helper) return;
    conn&c=it->second; id=c.id;
    if (n-c.ask_at>60000) {c.ask_at=n; c.asks=0;}
    if (!any||removed_.count(id)||!in_poll(p,id)) why="closed";
    else if (++c.asks>20) why="too many";
  }
  if (why.empty()) why=polls_.vote(j.contains("p")&&j["p"].is_string()?j["p"].get<std::string>():"",id,j.contains("i")&&j["i"].is_number_unsigned()?(int)std::min<uint64_t>(j["i"].get<uint64_t>(),99):-1);
  json a={{"type","ask_ack"},{"n",j["n"]},{"ok",why.empty()}};
  if (!why.empty()) a["why"]=why;
  ws.send(a.dump());
  if (why.empty()) push_desk(id);
}
void core::chat_piece(ix::WebSocket&ws,const std::string&b) {
  if (b.size()<34||b.size()>33+1024*1024) return;
  uint64_t n=0,at=0,have=0;
  for (size_t i=0;i<8;i++) {n=n<<8|(unsigned char)b[1+i]; at=at<<8|(unsigned char)b[25+i];}
  std::string id,ip,why; chat::entry done; bool chat_ok;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()||!it->second.authed||it->second.helper) return;
    id=it->second.id; ip=it->second.ip;
    chat_ok=chat_on_&&!removed_.count(id);
  }
  if (const std::string f=b.substr(9,16);works_.loading(id,f)) {      // for an assignment
    works::file x; works::work w;
    why=works_.piece(id,f,at,b.substr(33),now_ms(),have,x,w);
    json a={{"type","ask_ack"},{"n",n},{"ok",why.empty()},{"have",have}};
    if (!why.empty()) a["why"]=why;
    ws.send(a.dump());
    if (x.f.empty()) return;
    auth_->audit(ip,"assignment \""+w.title+"\": \""+x.name+"\" ("+size_say(x.size)+") from "+id+", "+x.student+(x.late?", late":""));
    push_desk(id);
    return;
  }
  if (!chat_ok) why="off";
  if (why.empty()) why=chat_.piece(id,b.substr(9,16),at,b.substr(33),now_ms(),have,done);
  json a={{"type","ask_ack"},{"n",n},{"ok",why.empty()},{"have",have}};
  if (!why.empty()) a["why"]=why;
  ws.send(a.dump());
  if (done.f.empty()) return;
  auth_->audit(ip,"file from "+id+": \""+done.name+"\" ("+size_say(done.size)+")");
  note("ask",id,done.name);
  lessons_.file(now_ms(),id,done.name,done.size);
  push_desk(id);
}

// ---------- updates ----------
static std::string pc_name(const std::string&id,bool helper) {return helper?id.substr(0,id.size()-hp::key_id("").size()):id;}
void core::upd_end(const std::string&pc,const upd_job&x) {
  const std::string s="update of the "+x.kind+" on "+pc+(x.st==3?" done":" failed: "+x.why);
  if (auth_) auth_->audit("server",s);
  log(x.st==3?lvl::info:lvl::warn,s);
}
void core::upd_head(ix::WebSocket&ws,const json&j) {
  auto s=[](const json&x,const char*k){return x.contains(k)&&x[k].is_string()?x[k].get<std::string>().substr(0,200):std::string();};
  std::string pc; upd_job done;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto c=conns_.find(&ws);
    if (c==conns_.end()) return;
    prog p;
    if (j.contains("build")&&j["build"].is_object()) p={s(j["build"],"sha"),s(j["build"],"os"),s(j["build"],"arch"),s(j["build"],"why")};
    c->second.self=p;
    c->second.side=c->second.helper?s(j,"agent"):"";
    pc=pc_name(c->second.id,c->second.helper);
    auto u=upd_.find({pc,c->second.helper?"helper":"agent"});
    if (u==upd_.end()||u->second.st!=2) return;
    u->second.st=p.sha==u->second.b.sha?3:4;
    if (u->second.st==4) u->second.why=s(j,"update_failed").empty()?"it still runs the old program":s(j,"update_failed");
    u->second.last=now_ms();
    done=u->second;
  }
  upd_end(pc,done);
}
void core::upd_msg(ix::WebSocket&ws,const std::string&type,const json&j) {
  std::string pc; upd_job x;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto u=std::find_if(upd_.begin(),upd_.end(),[&](const auto&y){return y.second.st==1&&y.second.ws==&ws;});
    if (u==upd_.end()) return;
    pc=u->first.first;
    u->second.last=now_ms();
    if (type=="update_get") {
      if (!j.contains("at")||!j["at"].is_number_unsigned()) return;
      u->second.at=j["at"].get<uint64_t>();
    } else if (j.contains("ok")&&j["ok"]==true) {u->second.st=2; u->second.ws=nullptr;}
    else {u->second.st=4; u->second.why=j.contains("why")&&j["why"].is_string()?j["why"].get<std::string>().substr(0,200):"failed";}
    x=u->second;
  }
  if (type=="update_get") {
    const std::string p=ups_.piece(x.b,x.at);
    if (!p.empty()) ws.sendBinary(p);        // else the program was replaced meanwhile: it times out
    return;
  }
  if (x.st==4) return upd_end(pc,x);
  if (!x.side) return;
  // the helper has put the agent's new program in place: the agent starts again by itself
  std::shared_ptr<ix::WebSocket> to;
  if (wsr_) for (const auto&c:wsr_->getClients()) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(c.get());
    if (it!=conns_.end()) {
      if (it->second.authed&&!it->second.helper&&it->second.id==pc) to=c;
      if (it->second.helper&&it->second.id==hp::key_id(pc)) it->second.side=x.b.sha;
    }
  }
  if (to) to->send(json{{"type","restart"}}.dump());
}
void core::upd_tick() {
  struct go {std::shared_ptr<ix::WebSocket> ws; json m;};
  std::vector<go> out; std::vector<std::pair<std::string,upd_job>> over;
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  {
    std::lock_guard<std::mutex> lock(mu_);
    const int64_t n=now_ms(); int loading=0;
    std::set<const void*> busy;
    auto fail=[&](const std::string&pc,upd_job&x,const char*why){x.st=4; x.why=why; x.last=n; over.push_back({pc,x});};
    for (auto&[k,x]:upd_) {
      if (x.st==1&&!conns_.count(x.ws)) fail(k.first,x,"the connection broke off");
      else if (x.st==1&&n-x.last>90000) fail(k.first,x,"no answer");
      else if (x.st==2&&n-x.last>300000) fail(k.first,x,"it did not come back");
      if (x.st==1) {loading++; busy.insert(x.ws);}
    }
    for (auto&[k,x]:upd_) if (x.st==0&&loading<8) {
      std::shared_ptr<ix::WebSocket> me,help; prog p; std::string side;
      for (auto&c:all) {
        auto it=conns_.find(c.get());
        if (it==conns_.end()||!it->second.authed||pc_name(it->second.id,it->second.helper)!=k.first) continue;
        if (it->second.helper) {help=c; side=it->second.side;}
        if (it->second.helper==(x.kind=="helper")) {me=c; p=it->second.self;}
      }
      if (!me) {fail(k.first,x,"offline"); continue;}
      auto l=lock_.find(k.first);
      if (x.kind=="agent"&&l!=lock_.end()&&l->second) {fail(k.first,x,"locked"); continue;}
      x.side=x.kind=="agent"&&!p.why.empty()&&p.why!="no-control"&&help&&side==p.sha;
      if (!p.why.empty()&&!x.side) {fail(k.first,x,p.why.c_str()); continue;}
      auto&to=x.side?help:me;
      if (busy.count(to.get())) continue;    // the helper's other update first
      // a helper that is starting again cannot take the agent's program at the same time
      auto h=upd_.find({k.first,"helper"});
      if (x.side&&h!=upd_.end()&&h->second.st==2) continue;
      x.st=1; x.ws=to.get(); x.at=0; x.last=n; loading++; busy.insert(to.get());
      json m={{"type","update"},{"sha",x.b.sha},{"size",x.b.size}};
      if (x.side) m["agent"]=true;
      out.push_back({to,m});
    }
  }
  for (auto&g:out) g.ws->send(g.m.dump());
  for (auto&[pc,x]:over) upd_end(pc,x);
}
ix::HttpResponsePtr core::upd_http(const std::string&u,bool post,const ix::HttpRequestPtr&rq,const json&j,const std::string&ip,const std::string&by,const std::string&name,
    const std::function<ix::HttpResponsePtr(int,const char*,const json&)>&reply) {
  auto str=[&](const char*k){return j.is_object()&&j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  if (!post) {
    json b=json::array(),p=json::array();
    for (auto&x:ups_.list()) b.push_back({{"kind",x.kind},{"os",x.os},{"arch",x.arch},{"size",x.size},{"sha",x.sha},{"at",x.at}});
    std::lock_guard<std::mutex> lock(mu_);
    std::map<std::string,json> pcs;
    const int64_t n=now_ms();
    for (auto&[id,m]:mah_) if (!removed_.count(id)) pcs[id]={{"id",id},{"on",std::strcmp(status_of(m,n),"offline")!=0}};
    for (auto&[w,c]:conns_) if (c.authed) {
      auto it=pcs.find(pc_name(c.id,c.helper));
      if (it!=pcs.end()) it->second[c.helper?"helper":"agent"]={{"sha",c.self.sha},{"os",c.self.os},{"arch",c.self.arch},{"why",c.self.why},{"side",c.side}};
    }
    static const char*const ST[]={"wait","load","start","done","failed"};
    for (auto&[k,x]:upd_) if (auto it=pcs.find(k.first);it!=pcs.end())
      it->second[k.second+"_job"]={{"st",ST[x.st]},{"why",x.why},{"part",x.b.size?(double)x.at/(double)x.b.size:0}};
    for (auto&[id,x]:pcs) p.push_back(x);
    return reply(200,"OK",{{"builds",b},{"pcs",p}});
  }
  if (u=="/updates/data") {
    auto h=[&](const char*k){auto i=rq->headers.find(k); return i==rq->headers.end()?std::string():i->second;};
    const std::string a=h("X-At");
    if (a.empty()||a.size()>12||a.find_first_not_of("0123456789")!=std::string::npos) return reply(400,"Bad Request",{{"error","needs X-File and X-At"}});
    uint64_t have=0; bool ready=false; updates::build b;
    const std::string why=ups_.data(name,h("X-File"),std::stoull(a),rq->body,have,b,ready);
    if (!why.empty()) return reply(why=="unknown"?404:why=="at"?409:why=="disk"?507:400,"Error",{{"error",why},{"have",have}});
    if (!ready) return reply(200,"OK",{{"ok",true},{"have",have}});
    auth_->audit(by,"update uploaded: "+b.kind+" for "+b.os+" "+b.arch+" ("+size_say(b.size)+", sha-256 "+b.sha.substr(0,16)+")");
    return reply(200,"OK",{{"ok",true},{"have",have},{"kind",b.kind},{"os",b.os},{"arch",b.arch}});
  }
  if (u=="/updates/new") {
    // the password again: what is uploaded here will run on every computer
    std::string why,id; int retry=0;
    if (!auth_->verify(ip,name,str("mine"),why,retry)) {
      auth_->audit(by,"update upload refused (wrong password)");
      return why=="locked"?reply(429,"Too Many Requests",{{"error",why},{"retry_s",retry}}):reply(403,"Forbidden",{{"error","wrong"}});
    }
    if (!j.contains("size")||!j["size"].is_number_unsigned()) return reply(400,"Bad Request",{{"error","needs \"size\""}});
    why=ups_.begin(name,j["size"].get<uint64_t>(),id);
    if (!why.empty()) return reply(why=="disk"?507:400,"Error",{{"error",why}});
    return reply(200,"OK",{{"ok",true},{"f",id}});
  }
  if (u=="/updates/delete") {
    if (!ups_.drop(str("kind"),str("os"),str("arch"))) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"update removed: "+str("kind")+" for "+str("os")+" "+str("arch"));
    return reply(200,"OK",{{"ok",true}});
  }
  // "/update": one computer, a group or all; "kind": only that program
  const std::string id=str("id"),gid=str("group"),kind=str("kind");
  const bool all=j.contains("all")&&j["all"]==true;
  if ((id.empty()&&gid.empty()&&!all)||(!kind.empty()&&kind!="agent"&&kind!="helper")) return reply(400,"Bad Request",{{"error","needs \"id\", \"group\" or \"all\""}});
  std::vector<std::string> ids; std::string to;
  if (!pick(!id.empty()?"pc":all?"all":"group",!id.empty()?id:gid,ids,to)) return reply(404,"Not Found",{{"error","unknown group"}});
  const std::set<std::string> want(ids.begin(),ids.end());
  const auto builds=ups_.list();
  int n=0;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!id.empty()&&(!mah_.count(id)||removed_.count(id))) return reply(404,"Not Found",{{"error","unknown id"}});
    for (auto&[w,c]:conns_) {
      const std::string pc=c.authed?pc_name(c.id,c.helper):"",k=c.helper?"helper":"agent";
      if (pc.empty()||!want.count(pc)||removed_.count(pc)||(!kind.empty()&&kind!=k)||c.self.sha.empty()) continue;
      const prog&me=c.self;
      auto b=std::find_if(builds.begin(),builds.end(),[&](const updates::build&x){return x.kind==k&&x.os==me.os&&x.arch==me.arch;});
      if (b==builds.end()||b->sha==me.sha) continue;
      upd_job&x=upd_[{pc,k}];
      if (x.b.size&&x.st<3) continue;        // on its way already
      x=upd_job{}; x.kind=k; x.b=*b; x.by=by; x.last=now_ms();
      n++;
    }
  }
  if (n) auth_->audit(by,"update of "+to+" started ("+std::to_string(n)+(n==1?" program)":" programs)"));
  return reply(200,"OK",{{"ok",true},{"n",n}});
}

// ---------- file manager ----------
core::fs_ans core::fs_ask(const std::string&id,bool full,json m,int wait_ms) {
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  const std::string want=full?hp::key_id(id):id;
  std::shared_ptr<ix::WebSocket> ws; uint64_t n=0; bool old=false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!mah_.count(id)||removed_.count(id)) return {404,"unknown id",""};
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it==conns_.end()||!it->second.authed||it->second.helper!=full||it->second.id!=want) continue;
      if (m.contains("what")&&m.value("type","")=="look"?it->second.look:it->second.fs) ws=c; else old=true;
    }
    if (!ws) return old?fs_ans{501,"too old",""}:fs_ans{409,"offline",""};
    n=++ctl_n_;
    fs_wait_[n].ws=ws.get();
  }
  if (!m.contains("type")) m["type"]="fs";
  m["n"]=n;
  ws->send(m.dump(-1,' ',false,json::error_handler_t::replace));
  std::unique_lock<std::mutex> lock(mu_);
  fs_cv_.wait_for(lock,std::chrono::milliseconds(wait_ms),[&]{return fs_wait_[n].done||!conns_.count(ws.get());});
  fs_ans a=fs_wait_[n].done?std::move(fs_wait_[n].a):conns_.count(ws.get())?fs_ans{504,"still working",""}:fs_ans{409,"offline",""};
  fs_wait_.erase(n);
  return a;
}
void core::fs_came(const ix::WebSocket&ws,uint64_t n,fs_ans a) {
  std::lock_guard<std::mutex> lock(mu_);
  auto it=fs_wait_.find(n);
  if (it==fs_wait_.end()||it->second.ws!=&ws||it->second.done) return;
  it->second.a=std::move(a); it->second.done=true;
  fs_cv_.notify_all();
}

// ---------- blocked websites ----------
core::web_state core::web() const {
  web_state w;
  {std::lock_guard<std::mutex> lock(mu_); w.on=web_on_; w.dns=web_dns_; w.ip=net_.net_ip;}
  std::lock_guard<std::mutex> lock(web_mu_);
  w.running=web_.running(); w.err=web_err_;
  if (ca_) {w.ca_since=ca_->since(); w.ca_until=ca_->until();}
  if (w.running) {w.up=web_.upstream(); if (w.up.empty()) w.err="no dns";}
  return w;
}
std::string core::set_web(bool on,const std::string&dns) {
  if (!dns.empty()&&!is_ip(dns)) return "bad dns";
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!dns.empty()&&dns==net_.net_ip) return "bad dns";        // it would ask itself
    web_on_=on; web_dns_=dns;
  }
  save_meta();
  web_apply();
  return "";
}
std::string core::set_webca(bool on) {
  std::string err,fp; std::shared_ptr<webca> c;
  std::lock_guard<std::mutex> lock(web_mu_);
  if (on) {
    c=webca::make(exe_dir(),err);
    if (!c) return err;
    fp=c->fp();
  } else if (!webca::drop(exe_dir())) return "webca.pem could not be deleted";
  ca_=c; web_.page(c);
  std::lock_guard<std::mutex> l2(mu_);
  ca_fp_=fp;
  return "";
}
void core::web_apply() {
  bool on; std::string dns,ip;
  {std::lock_guard<std::mutex> lock(mu_); on=web_on_; dns=web_dns_; ip=net_.net_ip;}
  std::string err;
  {
    std::lock_guard<std::mutex> lock(web_mu_);
    const bool was=web_.running();
    web_.stop(); web_err_.clear();
    if (!on) {if (was) log(lvl::info,"Website filter is off"); return;}
    web_.blocked=[this](const std::string&who,const std::string&name){return web_blocked(who,name);};
    if (!web_.start(ip,dns,err)) web_err_=err;
  }
  if (err.empty()) log(lvl::info,"Website filter (DNS) is on at "+ip);
  else log(lvl::err,"Website filter cannot open "+err+": used by another program, or not allowed (see the README)");
}
// the computer that asks is known by its address; one that is not gets what is for everyone.
// call with mu_
std::vector<std::string> core::ids_at(const std::string&ip) const {
  // connected ones with this address; if there are none, the last one that had it
  std::vector<std::string> ids; std::string last; int64_t at=-1;
  const int64_t n=now_ms();
  for (auto&[id,a]:addr_) {
    if (a!=ip||removed_.count(id)) continue;
    auto m=mah_.find(id);
    const int64_t s=m==mah_.end()?0:m->second.l_s;
    if (n-s<=30000) ids.push_back(id);
    if (s>at) {at=s; last=id;}
  }
  if (ids.empty()&&!last.empty()) ids.push_back(last);
  return ids;
}
bool core::sites_on(const blocklist&b,const std::vector<std::string>&ids,bool own) const {
  if (!b.on||b.sites.empty()) return false;
  if (b.kind=="all") return !own;
  for (auto&id:ids) {
    if (b.kind=="pc"&&b.target==id) return true;
    if (b.kind=="group"&&!own) for (auto&g:groups_) if (g.id==b.target&&std::count(g.ids.begin(),g.ids.end(),id)) return true;
  }
  return false;
}
bool core::web_blocked(const std::string&ip,const std::string&name) {
  const bool own=is_local(ip);
  const int64_t n=now_ms();
  std::lock_guard<std::mutex> lock(mu_);
  if (web_seen_.size()<2000||web_seen_.count(ip)) web_seen_[ip]=n;
  const std::vector<std::string> ids=ids_at(ip);
  for (auto&b:blocks_) {
    if (!sites_on(b,ids,own)) continue;
    for (auto&r:b.sites) if (sites::match(r,name)) {
      // pages look a blocked name up again and again: told once in 10 minutes
      const std::string who=ids.empty()?ip:ids.front();
      if (web_told_.size()>5000) web_told_.clear();
      int64_t&t=web_told_[who+" "+r];
      if (n-t>600000&&web_hits_.size()<200) {t=n; web_hits_.push_back({ids.empty()?"":who,ip,r});}
      return true;
    }
  }
  // focus mode. silent: pages and programs look up a lot by themselves
  const focus_now f=focus_for(ids,own);
  return f.by_site&&!sites::always(name)&&std::none_of(f.sites.begin(),f.sites.end(),[&](const std::string&r){return sites::match(r,name);});
}
std::set<std::string> core::web_list(const std::string&ip,bool&focus,std::set<std::string>&only) const {
  const bool own=is_local(ip);
  std::set<std::string> v;
  std::lock_guard<std::mutex> lock(mu_);
  if (!web_on_) return v;
  const std::vector<std::string> ids=ids_at(ip);
  for (auto&b:blocks_) if (sites_on(b,ids,own)) v.insert(b.sites.begin(),b.sites.end());
  const focus_now f=focus_for(ids,own);
  focus=f.by_site;
  // what is blocked stays blocked: in the browsers' policies an allowed name would win
  for (auto&s:f.sites) if (std::none_of(v.begin(),v.end(),[&](const std::string&r){return sites::match(r,s);})) only.insert(s);
  return v;
}
// ---------- notifications ----------
// off and restart: going down; crash: was not shut down properly; app: a program crashed;
// uac: windows asked for an administrator. the last three are off until turned on
static const std::pair<const char*,bool> NOTE_KINDS[]={{"off",true},{"restart",true},{"crash",true},{"storage",true},{"uac",true},{"login",true},
                                                       {"ask",true},{"hand",true},{"many",true},{"app",false},{"offline",false},{"block",false}};
std::vector<core::notice> core::notices() const {std::lock_guard<std::mutex> lock(mu_); return {notes_.begin(),notes_.end()};}
std::map<std::string,bool> core::notify() const {
  std::lock_guard<std::mutex> lock(mu_);
  std::map<std::string,bool> m;
  for (auto&[k,on]:NOTE_KINDS) {auto i=notify_.find(k); m[k]=i==notify_.end()?on:i->second;}
  return m;
}
bool core::set_notify(const std::string&kind,bool on) {
  if (!notify().count(kind)) return false;
  {std::lock_guard<std::mutex> lock(mu_); notify_[kind]=on;}
  save_meta();
  return true;
}
void core::note(const std::string&kind,const std::string&pc,const std::string&what) {
  const std::map<std::string,bool> on=notify();
  auto i=on.find(kind);
  if (i==on.end()||!i->second) return;
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t n=now_ms();
  note_n_=std::max(note_n_+1,(uint64_t)n);   // goes on rising after a server restart
  notes_.push_back({note_n_,n,kind,pc,what});
  if (notes_.size()>50) notes_.pop_front();
}
void core::happened(const std::string&kind,const std::string&pc,const std::string&ip,const std::string&what) {
  if (auth_) auth_->audit(ip,"event "+kind+" "+pc+": "+what);
  log(kind=="crash"||kind=="storage"||kind=="uac"?lvl::warn:lvl::info,pc+": "+kind+(what.empty()?"":", "+what));
  bool quiet; {std::lock_guard<std::mutex> lock(mu_); quiet=maint_.count(pc)>0;}      // somebody works on it
  if (!quiet&&(kind!="uac"||what!="refused")) note(kind,pc,what);
  if (kind=="crash"||kind=="app") {std::lock_guard<std::mutex> lock(mu_); auto&b=bad_[pc]; (kind=="app"?b.app:b.sys).push_back(now_ms());}
}
// what an agent told
void core::pc_event(const std::string&id,const std::string&ip,const std::string&kind,std::string what,int64_t at) {
  static const std::set<std::string> known={"off","restart","signout","app","uac","crash"};
  if (!known.count(kind)) return;
  std::string note;
  what=clean_message(what,note);
  if (what.size()>200) what.resize(200);
  for (char&c:what) if (c=='\n') c=' ';
  const int64_t n=now_ms();
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (removed_.count(id)) return;
    pc_state&p=pcs_[id];
    if (n-p.since>60000) {p.since=n; p.n=0;}
    if (++p.n>20) return;                    // a pc cannot fill the log
    if (kind=="off"||kind=="restart"||kind=="signout") p.ending=n;
    if (kind=="crash") {
      // told at every sign-in. the time may move a little when that pc's clock is set
      int64_t&c=crash_[id];
      const bool same=std::llabs(c-at)<600000;
      c=at;
      if (same||n-at>24*3600000LL) return;
    }
  }
  if (kind=="crash") save_meta();
  happened(kind,id,ip,kind=="off"?"shutting down":kind=="restart"?"restarting":kind=="signout"?"signed out"
    :kind=="crash"&&what.empty()?"was not shut down properly":what);
}
static const int64_t MONTH=30*24*3600000LL;
void core::load_crashes() {
  tl_query q; q.cat="pc"; q.most=1000; uint64_t next=0;
  const int64_t from=now_ms()-MONTH;
  std::map<std::string,bad_times> m;
  for (int k=0;k<200;k++) {
    bool over=false;
    for (auto&e:read_timeline(exe_dir()+"/audit.log",q,next)) {
      std::tm t{}; std::istringstream s(e.time); s>>std::get_time(&t,"%Y-%m-%d %H:%M:%S"); t.tm_isdst=-1;
      const int64_t at=s.fail()?0:(int64_t)std::mktime(&t)*1000;
      if (at<from) {over=true; break;}
      if (e.ev=="crash") m[e.pc].sys.push_front(at); else if (e.ev=="app") m[e.pc].app.push_front(at);
    }
    if (over||!next) break;
    q.before=next;
  }
  std::lock_guard<std::mutex> lock(mu_);
  bad_=std::move(m);
}
void core::sw_ended(const software::end&e) {
  const std::string what=std::string(e.j.op=="remove"?"software removed: ":"software installed: ")+e.j.it.name+" on "+e.pc+(e.why.empty()?"":" did not work: "+e.why.substr(0,200));
  if (auth_) auth_->audit("server",e.why.empty()?what:"software: "+e.j.it.name+" on "+e.pc+": "+(e.j.op=="remove"?"removing":"installing")+" did not work: "+e.why.substr(0,200));
  if (!e.why.empty()) return;
  // what is there now
  std::shared_ptr<ix::WebSocket> to;
  if (wsr_) for (const auto&c:wsr_->getClients()) {
    std::lock_guard<std::mutex> lock(mu_);
    auto i=conns_.find(c.get()); if (i!=conns_.end()&&i->second.authed&&i->second.look&&!i->second.helper&&i->second.id==e.pc) {to=c; break;}
  }
  if (to) to->send(json{{"type","look"},{"n",0},{"what","inv"}}.dump());
}
void core::dock_ended(const dockjobs::end&e) {
  std::string r; for (auto&x:e.risks) if (r.size()<300) r+=(r.empty()?" (allowed: ":", ")+x;
  if (auth_) auth_->audit(e.by,e.what+" on "+e.pc+(r.empty()?"":r+")")+(e.why.empty()?"":" (did not work: "+e.why.substr(0,200)+")"));
}
void core::dock_tick() {
  std::vector<dockjobs::end> ended; const auto v=dock_.next(now_ms(),ended); if (v.empty()&&ended.empty()) return;
  auto hs=helpers();                         // one that has gone meanwhile: "docker_jobs" of its next connection ends it
  for (auto&o:v) if (auto h=hs.find(o.pc);h!=hs.end()) h->second->send(o.msg.dump(-1,' ',false,json::error_handler_t::replace));
  for (auto&e:ended) dock_ended(e);
}
void core::sw_tick() {
  std::map<std::string,std::pair<std::string,std::string>> here; std::map<std::string,std::shared_ptr<ix::WebSocket>> hs=helpers();
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&[id,c]:hs) {auto i=conns_.find(c.get()); if (i!=conns_.end()&&i->second.sw&&!removed_.count(id)) here[id]={i->second.self.os,i->second.nonce};}
  }
  std::vector<software::end> ended;
  for (auto&o:sw_.tick(now_ms(),here,ended)) hs[o.pc]->send(o.msg.dump(-1,' ',false,json::error_handler_t::replace));
  for (auto&e:ended) sw_ended(e);
}
void core::tell(const cases::item&i) {
  if (i.id.empty()) return;
  notifier::event e; e.key=i.key.empty()?"own|"+i.id:i.key; e.kind=i.kind; e.title=i.title; e.text=i.text; e.at=now_ms(); std::map<std::string,std::string> nm;
  for (auto&m:machines()) if (!m.name.empty()) nm[m.id]=m.name;
  for (auto&p:i.pcs) e.pcs.push_back(nm.count(p)?nm[p]:p);
  note_.raise(e); if (!i.owner.empty()) note_.taken(e.key);
}
// a service that stopped or works again: an incident, as with a group alert
void core::mon_tick() {
  const int64_t n=now_ms();
  for (auto&e:mon_.tick(n)) {
    const std::string k="service_down|"+e.d.id;
    if (e.up) {inc_.over(k,n); note_.clear(k,n); log(lvl::info,"Service works again: "+e.d.name); continue;}
    cases::item i,o; bool fresh; i.key=k; i.kind="service_down"; i.title=e.d.name; i.text=e.why; inc_.cause(i,n,o,fresh); tell(o);
    if (fresh&&auth_) auth_->audit("server","incident: service_down "+e.d.name);
    log(lvl::warn,"Service does not work: "+e.d.name+" ("+e.why+")");
  }
}
void core::topo_tick() {
  std::vector<std::shared_ptr<ix::WebSocket>> to,all; if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  const int64_t n=now_ms();
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) {
      auto i=conns_.find(c.get()); if (i==conns_.end()||!i->second.authed||!i->second.topo||i->second.helper||removed_.count(i->second.id)) continue;
      auto a=topo_ask_.find(i->second.id); if (a!=topo_ask_.end()&&n-a->second<1800000) continue;
      topo_ask_[i->second.id]=n; to.push_back(c); if (to.size()==10) break;
    }
  }
  for (auto&c:to) c->send(json{{"type","look"},{"n",0},{"what","topo"}}.dump());
}
// what the AI tools used: after connecting and every half hour, five computers a second
void core::ai_tick() {
  std::vector<std::shared_ptr<ix::WebSocket>> to,all; if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  const int64_t n=now_ms();
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) {
      auto i=conns_.find(c.get()); if (i==conns_.end()||!i->second.authed||!i->second.ai||i->second.helper||removed_.count(i->second.id)) continue;
      auto a=ai_ask_.find(i->second.id); if (a!=ai_ask_.end()&&n-a->second<1800000) continue;
      ai_ask_[i->second.id]=n; to.push_back(c); if (to.size()==5) break;
    }
  }
  for (auto&c:to) c->send(json{{"type","look"},{"n",0},{"what","ai"}}.dump());
}
void core::inv_tick() {
  std::shared_ptr<ix::WebSocket> to;
  {
    std::vector<std::shared_ptr<ix::WebSocket>> all;
    if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
    const int64_t n=now_ms();
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&c:all) {
      auto i=conns_.find(c.get());
      if (i==conns_.end()||!i->second.authed||!i->second.look||i->second.helper||removed_.count(i->second.id)) continue;
      if (inv_now_.erase(i->second.id)) {inv_ask_[i->second.id]=n; to=c; break;}
      if (n-inv_.at(i->second.id)<24*3600000LL) continue;
      int64_t&a=inv_ask_[i->second.id]; if (n-a<3600000) continue;
      a=n; to=c; break;
    }
  }
  if (to) to->send(json{{"type","look"},{"n",0},{"what","inv"}}.dump());
}
// computers that went without a word at about the same time have one cause: a switch, the wi-fi, the power
void core::lost_tick(const std::vector<mah>&now,int64_t n) {
  if (lost_.empty()||(n-lost_new_<10000&&n-lost_.front().at<90000)) return;
  std::vector<lost_pc> v; v.swap(lost_);
  std::set<std::string> ids; int64_t a=INT64_MAX,b=0;
  for (auto&x:v) {ids.insert(x.id); a=std::min(a,x.at); b=std::max(b,x.at);}
  if (ids.size()<3) return;
  const auto net=[](std::string s){if (s.rfind("::ffff:",0)==0) s=s.substr(7); const size_t c=s.rfind('.'); return c==std::string::npos?s:s.substr(0,c)+".x";};
  std::set<std::string> nets,rest; size_t left=0;
  for (auto&x:v) nets.insert(net(x.ip));
  for (auto&m:now) if (!ids.count(m.id)&&n-m.l_s<20000) {left++; rest.insert(net(m.ip));}
  std::string where;
  {
    std::lock_guard<std::mutex> lock(mu_);
    size_t best=SIZE_MAX;
    for (auto&g:groups_) if (g.ids.size()<best&&std::all_of(ids.begin(),ids.end(),[&](const std::string&i){return std::find(g.ids.begin(),g.ids.end(),i)!=g.ids.end();})) {best=g.ids.size(); where="all in group \""+g.name+"\"";}
  }
  std::set<std::string> still; for (auto&m:now) if (!ids.count(m.id)&&n-m.l_s<20000) still.insert(m.id);
  const std::string shared=topo_.lost(ids,still,n);
  if (!left) where="no other computer is connected";
  else if (where.empty()&&!shared.empty()) where=shared;
  else if (where.empty()&&nets.size()==1&&!rest.count(*nets.begin())) where="all in the network "+*nets.begin();
  std::string list; size_t k=0;
  for (auto&i:ids) {if (k++==20) {list+=" and "+std::to_string(ids.size()-20)+" more"; break;} list+=(list.empty()?"":", ")+i;}
  happened("many","*","server",std::to_string(ids.size())+" of "+std::to_string(ids.size()+left)+" computers lost the connection within "+std::to_string(std::max<int64_t>(1,(b-a+999)/1000))+" s"+(where.empty()?"":", "+where)+": "+list);
}
// ---------- maintenance, bookmarks, class templates ----------
json core::tpl_json(const class_tpl&t) {
  return {{"id",t.id},{"name",t.name},{"kind",t.kind},{"target",t.target},{"lists",t.lists},{"focus",t.focus},{"marks",t.marks},{"text",t.text},{"chat",t.chat}};
}
void core::load_tools(const json&j) {
  if (j.contains("dev")&&j["dev"].is_object()&&dev_.empty())
    for (auto&[id,x]:j["dev"].items()) if (x.is_array()&&x.size()==5&&std::all_of(x.begin(),x.end(),[](const json&b){return b.is_boolean();})) dev_[id]={x[0],x[1],x[2],x[3],x[4],json(),json()};
  if (j.contains("maint")&&j["maint"].is_object()&&maint_.empty())
    for (auto&[id,x]:j["maint"].items()) try {maint_[id]={x.at("text"),x.at("by"),x.at("at")};} catch (const json::exception&) {}
  if (j.contains("marks")&&j["marks"].is_array()&&marks_.empty())
    for (auto&x:j["marks"]) try {marks_.push_back({x.at("id"),x.at("name"),x.at("kind"),x.at("what"),x.at("teach")});} catch (const json::exception&) {}
  if (j.contains("templates")&&j["templates"].is_array()&&tpls_.empty())
    for (auto&x:j["templates"]) try {tpls_.push_back({x.at("id"),x.at("name"),x.at("kind"),x.at("target"),x.at("focus"),x.at("text"),x.at("lists"),x.at("marks"),x.at("chat")});} catch (const json::exception&) {}
}
void core::set_chat(bool on) {
  {std::lock_guard<std::mutex> lock(mu_); chat_on_=on;}
  save_meta();
  if (!on) help_end("","server","gone");
  push_desk("");
}
json core::run_bookmark(const bookmark&b,const std::vector<std::string>&ids,const std::string&to,const std::string&by) {
  json done=json::array(),failed=json::array(); std::string bad;
  for (auto&r:control(ids,"bookmark",json{{"kind",b.kind},{"what",b.what}}.dump())) {
    if (r.st==502&&r.why=="unknown action") {r.st=501; r.why.clear();}
    if (r.st!=200) {failed.push_back({{"id",r.id},{"status",r.st},{"why",r.why}}); bad+="; "+r.id+": "+ctl_say(r); continue;}
    json x={{"id",r.id}};
    const json d=json::parse(r.data,nullptr,false);
    if (d.is_array()&&!d.empty()&&d[0].is_object()) for (const char*k:{"say","waits","code","name"}) if (d[0].contains(k)) x[k]=d[0][k];
    done.push_back(x);
  }
  auth_->audit(by,"start of bookmark \""+b.name+"\" on "+to+": "+std::to_string(done.size())+" of "+std::to_string(done.size()+failed.size())+" done"+bad.substr(0,1000));
  return {{"done",done},{"failed",failed}};
}
void core::tpl_start(const class_tpl&t,const std::string&by,int role) {
  json u={{"lists",json::array()},{"focus",""},{"chat",false}};
  for (auto&x:blocklists()) if (!x.on&&std::find(t.lists.begin(),t.lists.end(),x.id)!=t.lists.end()) {
    blocklist b=x; std::string bad; b.on=true;
    if (set_blocklist(b,bad).empty()) {u["lists"].push_back(b.id); auth_->audit(by,"block list \""+b.name+"\" on (template)");}
  }
  for (auto&x:focus_lists()) if (x.id==t.focus&&!x.until) {
    focus_list f;
    if (run_focus(x.id,x.mins,true,f).empty()) {u["focus"]=x.id; auth_->audit(by,"focus mode \""+x.name+"\" on (template)");}
  }
  bool chat; std::vector<bookmark> go;
  {
    std::lock_guard<std::mutex> lock(mu_);
    chat=chat_on_;
    for (auto&b:marks_) if ((b.teach||role>=STAFF)&&std::find(t.marks.begin(),t.marks.end(),b.id)!=t.marks.end()) go.push_back(b);
  }
  if (t.chat&&!chat) {set_chat(true); u["chat"]=true; auth_->audit(by,"messages from students on (template)");}
  lessons_.undo(u);                          // before the slow part
  std::vector<std::string> ids; std::string to;
  if (!pick(t.kind,t.target,ids,to)) return;
  for (auto&b:go) run_bookmark(b,ids,to,by);
  if (!t.text.empty()) {control(ids,"message",t.text); auth_->audit(by,"message to "+to+": \""+t.text+"\" (template)");}
}
void core::tpl_undo(const json&u) {
  if (u.contains("lists")&&u["lists"].is_array()) for (auto&x:blocklists()) if (x.on&&std::find(u["lists"].begin(),u["lists"].end(),json(x.id))!=u["lists"].end()) {
    blocklist b=x; std::string bad; b.on=false;
    if (set_blocklist(b,bad).empty()) auth_->audit("server","block list \""+b.name+"\" off, the class session is over");
  }
  if (u.contains("focus")&&u["focus"].is_string()) for (auto&x:focus_lists()) if (x.id==u["focus"].get<std::string>()&&x.until) {
    focus_list f; if (run_focus(x.id,0,false,f).empty()) auth_->audit("server","focus mode \""+x.name+"\" ended, the class session is over");
  }
  if (u.contains("chat")&&u["chat"]==true) {set_chat(false); auth_->audit("server","messages from students off, the class session is over");}
}
// once a second: who came, who went without a word, whose disk is full
void core::watch_pcs(const std::vector<mah>&now,int64_t n) {
  struct ev {std::string kind,id,ip,what;};
  std::vector<ev> v;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&m:now) {
      if (m.l_s<started_) continue;          // from before the server started
      pc_state&p=pcs_[m.id];
      const int is=n-m.l_s<20000?1:2;
      if (p.seen==1&&is==2&&n-p.ending>120000) v.push_back({"offline",m.id,m.ip,"connection lost"});
      if (p.seen==2&&is==1) v.push_back({"on",m.id,m.ip,"connected again"});
      p.seen=is;
      if (is==1&&!p.low&&m.disk>=95) {p.low=true; v.push_back({"storage",m.id,m.ip,std::to_string((int)m.disk)+"% full"});}
      else if (is==1&&m.disk<92) p.low=false;
    }
  }
  for (auto&e:v) {
    happened(e.kind,e.id,e.ip,e.what);
    if (e.kind=="offline") for (auto&m:now) if (m.id==e.id&&!m.maint) {lost_.push_back({e.id,e.ip,m.l_s}); lost_new_=n;}
  }
  lost_tick(now,n);
  if (n/60000!=(n-1000)/60000) {             // once a minute
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&[id,b]:bad_) for (auto*d:{&b.sys,&b.app}) while (!d->empty()&&d->front()<n-MONTH) d->pop_front();
  }
}
// its own thread: telling a student waits for the computer's answer
void core::web_loop() {
  std::map<std::string,int64_t> said;        // not one message after the other
  while (run_) {
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    std::vector<web_hit> v; bool save=false;
    {
      std::lock_guard<std::mutex> lock(mu_);
      v.swap(web_hits_); std::swap(save,addr_new_);
      for (auto&h:v) if (!h.id.empty()) {hit_t&x=hits_[h.id]; x.app=h.site; x.why.clear(); x.at=now_ms(); x.site=true;}
    }
    if (save) save_meta();
    std::map<std::string,std::string> tell;
    for (auto&h:v) {
      const std::string who=h.id.empty()?h.ip:h.id;
      if (auth_) auth_->audit(h.ip,"website blocked on "+who+": "+h.site);
      log(lvl::info,"Website blocked on "+who+": "+h.site);
      note("block",who,h.site);
      if (h.id.empty()||now_ms()-said[h.id]<30000) continue;
      std::string&t=tell[h.id]; t+=(t.empty()?"":", ")+h.site;
    }
    for (auto&[id,t]:tell) {
      if (!run_) return;
      said[id]=now_ms();
      control({id},"warn","เว็บไซต์นี้ถูกจำกัดสิทธิการเข้าถึงโดยคุณครู: "+t+"\nAccess to this website has been restricted by your teacher: "+t);
    }
  }
}

std::string core::drop_group(const std::string&id) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=std::find_if(groups_.begin(),groups_.end(),[&](const pc_group&g){return g.id==id;});
    if (it==groups_.end()) return "unknown";
    groups_.erase(it);
    sched_.erase(std::remove_if(sched_.begin(),sched_.end(),[&](const schedule&s){return s.kind=="group"&&s.target==id;}),sched_.end());
    blocks_.erase(std::remove_if(blocks_.begin(),blocks_.end(),[&](const blocklist&b){return b.kind=="group"&&b.target==id;}),blocks_.end());
    focus_.erase(std::remove_if(focus_.begin(),focus_.end(),[&](const focus_list&f){return f.kind=="group"&&f.target==id;}),focus_.end());
  }
  save_meta();
  push_blocks();
  return "";
}

// ---------- scheduled shutdown and restart ----------
static const int64_t WARN_MS=60000;          // students are told this long before
static const int64_t LATE_MS=60000;          // later than this: missed, not done late
static const int64_t KEEP_MS=24LL*60*60*1000;   // one that ran once stays listed, with its result

std::vector<core::schedule> core::schedules() const {
  std::lock_guard<std::mutex> lock(mu_);
  return sched_;
}
bool core::pick(const std::string&kind,const std::string&target,std::vector<std::string>&ids,std::string&who,bool whole) const {
  std::lock_guard<std::mutex> lock(mu_);
  if (kind=="pc") {ids={target}; who=target; return true;}
  if (kind=="all") {
    who="all computers";
    for (auto&[x,m]:mah_) if (!removed_.count(x)&&(whole||!maint_.count(x))) ids.push_back(x);
    return true;
  }
  for (auto&g:groups_) if (g.id==target) {
    who="group \""+g.name+"\"";
    for (auto&x:g.ids) if (mah_.count(x)&&!removed_.count(x)&&(whole||!maint_.count(x))) ids.push_back(x);
    return true;
  }
  return false;
}
std::string core::set_schedule(schedule&s) {
  std::sort(s.days.begin(),s.days.end());
  s.days.erase(std::unique(s.days.begin(),s.days.end()),s.days.end());
  if (!sched_ok(s)) return "bad";
  s.next=next_run(s,now_ms());
  if (!s.next) return "past";
  s.warned=s.last=0; s.missed=false; s.res.clear();
  schedule was;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (s.kind=="pc"&&!mah_.count(s.target)&&!meta_.count(s.target)&&!specs_.count(s.target)) return "unknown target";
    if (s.kind=="group"&&std::none_of(groups_.begin(),groups_.end(),[&](const pc_group&g){return g.id==s.target;})) return "unknown target";
    if (s.id.empty()) {
      if (sched_.size()>=100) return "too many";
      int n=0;
      for (auto&x:sched_) n=std::max(n,std::atoi(x.id.c_str()+1));
      s.id="s"+std::to_string(n+1);
      sched_.push_back(s);
    } else {
      auto it=std::find_if(sched_.begin(),sched_.end(),[&](const schedule&x){return x.id==s.id;});
      if (it==sched_.end()) return "unknown";
      was=*it;
      *it=s;
    }
  }
  save_meta();
  if (was.next&&was.warned==was.next) sched_tell(was,true);   // they were told the old time
  return "";
}
std::string core::drop_schedule(const std::string&id) {
  schedule was;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=std::find_if(sched_.begin(),sched_.end(),[&](const schedule&x){return x.id==id;});
    if (it==sched_.end()) return "unknown";
    was=*it;
    sched_.erase(it);
  }
  save_meta();
  if (was.next&&was.warned==was.next) sched_tell(was,true);
  return "";
}
// a group or the whole room never takes this server down with it (by its own id it can be
// done): takes its computer out of ids and returns it
std::vector<std::string> core::own_out(const schedule&s,std::vector<std::string>&ids) const {
  std::vector<std::string> own;
  if (s.kind=="pc") return own;
  for (auto&m:machines()) {
    auto it=std::find(ids.begin(),ids.end(),m.id);
    if (it!=ids.end()&&is_local(m.ip)) {own.push_back(m.id); ids.erase(it);}
  }
  return own;
}
void core::sched_tell(const schedule&s,bool off) {
  std::vector<std::string> ids; std::string who;
  if (!pick(s.kind,s.target,ids,who)) return;
  own_out(s,ids);
  const bool re=s.action=="reboot";
  const std::string at=local_text(s.next,"%H:%M");
  control(ids,"warn",off
    ?std::string(re?"กำหนดการรีสตาร์ตเวลา ":"กำหนดการปิดเครื่องเวลา ")+at+" ถูกยกเลิกแล้ว\n"+(re?"The restart at ":"The shutdown at ")+at+" has been cancelled."
    :std::string(re?"เครื่องนี้จะรีสตาร์ตเวลา ":"เครื่องนี้จะปิดเวลา ")+at+" กรุณาบันทึกงานโดยทันที\nThis computer will "+(re?"restart":"shut down")+" at "+at+". Please save your work now.");
}
void core::sched_run(const schedule&s) {
  std::vector<std::string> ids; std::string who;
  if (!pick(s.kind,s.target,ids,who)) return;
  std::vector<ctl_res> res;
  for (auto&id:own_out(s,ids)) res.push_back({id,423,""});
  for (auto&r:control(ids,s.action,"")) res.push_back(r);
  size_t done=0;
  std::string bad;
  for (auto&r:res) {
    if (r.st==200) {done++; continue;}
    bad+="; "+r.id+": "+ctl_say(r);
  }
  const std::string what="scheduled "+s.action+" of "+who+": "+std::to_string(done)+" of "+std::to_string(res.size())+" done";
  if (auth_) auth_->audit("server",what+bad);
  log(done==res.size()?lvl::info:lvl::warn,what);
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&x:sched_) if (x.id==s.id&&x.last==s.last) x.res=res;     // not one changed meanwhile
  }
  save_meta();
}
void core::sched_loop() {
  while (run_) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const int64_t n=now_ms();
    std::vector<schedule> warn,fire,late;
    bool changed=false;
    {
      std::lock_guard<std::mutex> lock(mu_);
      for (auto it=sched_.begin();it!=sched_.end();) {
        schedule&s=*it;
        if (!s.next) {
          if (n-s.last>KEEP_MS) {it=sched_.erase(it); changed=true; continue;}
        } else if (n>=s.next) {
          s.missed=n-s.next>LATE_MS;
          s.last=n; s.res.clear();
          (s.missed?late:fire).push_back(s);
          s.next=s.days.empty()?0:next_run(s,n);
          changed=true;
        } else if (s.next-n<=WARN_MS&&s.warned!=s.next) {s.warned=s.next; warn.push_back(s);}
        ++it;
      }
    }
    if (changed) save_meta();                // first: a server that stops now must not do it twice
    for (auto&s:late) {
      const std::string what="scheduled "+s.action+" "+s.id+" at "+local_text(s.next,"%Y-%m-%d %H:%M")+" was missed (the server was off or asleep)";
      if (auth_) auth_->audit("server",what);
      log(lvl::warn,what);
    }
    for (auto&s:fire) sched_run(s);
    for (auto&s:warn) sched_tell(s,false);
  }
}

// machines.json: {"machines":{"<id>":{"name":"...","desc":"..."}},"removed":["<id>"],
//                 "groups":[{"id":"g1","name":"...","ids":["<id>"]}],
//                 "schedules":[{"id":"s1","action":"shutdown","kind":"group","target":"g1","time":"16:30",
//                               "date":"","days":[1,2],"next":0,"last":0,"missed":false,"res":[]}],
//                 "blocklists":[{"id":"b1","name":"...","kind":"all","target":"","apps":["roblox*"],
//                                "sites":["youtube.com"],"on":true}],
//                 "web":{"on":true,"dns":""},"addr":{"<id>":"192.168.1.20"},
//                 "notify":{"app":true},"crash":{"<id>":1766229243000}}
void core::load_meta() {
  std::string p=exe_dir()+"/machines.json";
  std::error_code ec;
  if (!std::filesystem::exists(p,ec)) return;
  json j=json::parse(read_f(p),nullptr,false);
  if (j.is_discarded()||!j.is_object()) {log(lvl::warn,"machines.json is not valid JSON, ignoring it");return;}
  std::lock_guard<std::mutex> lock(mu_);
  if (j.contains("machines")&&j["machines"].is_object())
    for (auto&[id,v]:j["machines"].items()) {
      if (!v.is_object()) continue;
      meta m{v.value("name",""),v.value("desc","")};
      if (!m.name.empty()||!m.desc.empty()) meta_[id]=m;
    }
  if (j.contains("removed")&&j["removed"].is_array())
    for (auto&id:j["removed"]) if (id.is_string()) removed_.insert(id.get<std::string>());
  if (j.contains("groups")&&j["groups"].is_array()&&groups_.empty())
    for (auto&g:j["groups"]) {
      auto text=[&](const char*k){return g.is_object()&&g.contains(k)&&g[k].is_string()?g[k].get<std::string>():std::string();};
      pc_group x{text("id"),text("name"),{}};
      if (x.id.size()<2||x.id[0]!='g'||x.name.empty()) continue;
      if (g.contains("ids")&&g["ids"].is_array())
        for (auto&i:g["ids"]) if (i.is_string()) x.ids.push_back(i.get<std::string>());
      groups_.push_back(std::move(x));
    }
  if (j.contains("schedules")&&j["schedules"].is_array()&&sched_.empty())
    for (auto&v:j["schedules"]) {
      if (!v.is_object()) continue;
      auto text=[&](const char*k){return v.contains(k)&&v[k].is_string()?v[k].get<std::string>():std::string();};
      auto num=[&](const char*k){return v.contains(k)&&v[k].is_number_integer()?v[k].get<int64_t>():int64_t(0);};
      schedule s;
      s.id=text("id"); s.action=text("action"); s.kind=text("kind"); s.target=text("target"); s.time=text("time"); s.date=text("date");
      if (v.contains("days")&&v["days"].is_array()) for (auto&d:v["days"]) if (d.is_number_integer()) s.days.push_back(d.get<int>());
      if (s.id.size()<2||s.id[0]!='s'||!sched_ok(s)) continue;
      s.next=num("next"); s.last=num("last");   // a next that is over by now counts as missed
      s.missed=v.contains("missed")&&v["missed"]==true;
      if (v.contains("res")&&v["res"].is_array())
        for (auto&r:v["res"]) if (r.is_object()&&r.contains("id")&&r["id"].is_string()&&r.contains("st")&&r["st"].is_number_integer())
          s.res.push_back({r["id"].get<std::string>(),r["st"].get<int>(),r.contains("why")&&r["why"].is_string()?r["why"].get<std::string>():std::string()});
      sched_.push_back(std::move(s));
    }
  if (j.contains("blocklists")&&j["blocklists"].is_array()&&blocks_.empty())
    for (auto&v:j["blocklists"]) {
      if (!v.is_object()) continue;
      auto text=[&](const char*k){return v.contains(k)&&v[k].is_string()?v[k].get<std::string>():std::string();};
      blocklist b{text("id"),text("name"),text("kind"),text("target"),{},v.contains("on")&&v["on"]==true};
      if (v.contains("apps")&&v["apps"].is_array())
        for (auto&a:v["apps"]) if (a.is_string()) {const std::string n=apps::norm(a.get<std::string>()); if (apps::bad_rule(n).empty()) b.apps.push_back(n);}
      if (v.contains("sites")&&v["sites"].is_array())
        for (auto&a:v["sites"]) if (a.is_string()) {const std::string n=sites::norm(a.get<std::string>()); if (sites::bad_rule(n).empty()) b.sites.push_back(n);}
      if (b.id.size()<2||b.id[0]!='b'||b.name.empty()||(b.apps.empty()&&b.sites.empty())) continue;
      blocks_.push_back(std::move(b));
    }
  if (j.contains("focus")&&j["focus"].is_array()&&focus_.empty())
    for (auto&v:j["focus"]) {
      try {
        focus_list f{v.at("id"),v.at("name"),v.at("kind"),v.at("target"),v.at("apps"),v.at("sites"),v.at("mins"),v.at("until")};
        std::string bad;
        if (f.id.size()>1&&f.id[0]=='f'&&!f.name.empty()&&f.mins>=0&&f.mins<=focus_list::MOST&&clean_focus(f,bad).empty()) focus_.push_back(std::move(f));
      } catch (const json::exception&) {}    // a damaged one is left out
    }
  load_tools(j);
  if (j.contains("web")&&j["web"].is_object()) {
    const json&w=j["web"];
    web_on_=w.contains("on")&&w["on"]==true;
    if (w.contains("dns")&&w["dns"].is_string()&&is_ip(w["dns"].get<std::string>())) web_dns_=w["dns"].get<std::string>();
  }
  if (j.contains("notify")&&j["notify"].is_object())
    for (auto&[k,on]:j["notify"].items()) if (on.is_boolean()) notify_[k]=on.get<bool>();
  if (j.contains("crash")&&j["crash"].is_object())
    for (auto&[id,at]:j["crash"].items()) if (at.is_number_integer()) crash_[id]=at.get<int64_t>();
  if (j.contains("addr")&&j["addr"].is_object())
    for (auto&[id,a]:j["addr"].items()) if (a.is_string()&&is_ip(a.get<std::string>())) addr_[id]=a.get<std::string>();
  if (j.contains("bans")&&j["bans"].is_array()&&bans_.empty())
    for (auto&x:j["bans"]) {
      try {
        ban b{x.at("key"),x.at("id"),x.at("name"),x.at("ip"),{},x.at("by"),x.at("at"),x.at("tried")};
        for (auto&m:x.at("macs")) if (mac_ok(m.get<std::string>())) b.macs.push_back(m.get<std::string>());
        if (!b.key.empty()&&!b.id.empty()) bans_.push_back(std::move(b));
      } catch (const json::exception&) {log(lvl::warn,"A ban in machines.json is damaged and does not count");}
    }
  chat_on_=j.contains("chat")&&j["chat"]==true;
  autostart_=!(j.contains("autostart")&&j["autostart"]==false);   // on unless it was turned off
  if (j.contains("macs")&&j["macs"].is_object())
    for (auto&[id,a]:j["macs"].items()) if (a.is_array())
      for (auto&x:a) if (x.is_string()&&mac_ok(x.get<std::string>())&&macs_[id].size()<4) macs_[id].push_back(x.get<std::string>());
}
std::vector<std::string> core::asleep() const {
  std::vector<std::string> v;
  const int64_t n=now_ms();
  std::lock_guard<std::mutex> lock(mu_);
  for (auto&[id,a]:macs_) {
    auto m=mah_.find(id);
    if (!a.empty()&&!removed_.count(id)&&(m==mah_.end()||!std::strcmp(status_of(m->second,n),"offline"))) v.push_back(id);
  }
  return v;
}

void core::save_meta() {
  json j={{"machines",json::object()},{"removed",json::array()},{"groups",json::array()},{"schedules",json::array()},{"blocklists",json::array()}};
  for (auto&b:blocklists()) j["blocklists"].push_back({{"id",b.id},{"name",b.name},{"kind",b.kind},{"target",b.target},{"apps",b.apps},{"sites",b.sites},{"on",b.on}});
  j["focus"]=json::array();
  for (auto&f:focus_lists()) j["focus"].push_back({{"id",f.id},{"name",f.name},{"kind",f.kind},{"target",f.target},{"apps",f.apps},{"sites",f.sites},{"mins",f.mins},{"until",f.until}});
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&[id,m]:meta_) j["machines"][id]={{"name",m.name},{"desc",m.desc}};
    for (auto&id:removed_) j["removed"].push_back(id);
    j["bans"]=json::array(); for (auto&b:bans_) j["bans"].push_back({{"key",b.key},{"id",b.id},{"name",b.name},{"ip",b.ip},{"macs",b.macs},{"by",b.by},{"at",b.at},{"tried",b.tried}});
    j["web"]={{"on",web_on_},{"dns",web_dns_}};
    j["chat"]=chat_on_; j["autostart"]=autostart_.load(); j["addr"]=addr_; j["macs"]=macs_;
    j["notify"]=notify_; j["crash"]=crash_;
    j["dev"]=json::object(); for (auto&[id,x]:dev_) j["dev"][id]={x.mic,x.cam,x.usb,x.a_did,x.h_did};
    j["maint"]=json::object(); j["marks"]=json::array(); j["templates"]=json::array();
    for (auto&[id,x]:maint_) j["maint"][id]={{"text",x.text},{"by",x.by},{"at",x.at}};
    for (auto&b:marks_) j["marks"].push_back({{"id",b.id},{"name",b.name},{"kind",b.kind},{"what",b.what},{"teach",b.teach}});
    for (auto&x:tpls_) j["templates"].push_back(tpl_json(x));
    for (auto&g:groups_) j["groups"].push_back({{"id",g.id},{"name",g.name},{"ids",g.ids}});
    for (auto&s:sched_) {
      json res=json::array();
      for (auto&r:s.res) res.push_back({{"id",r.id},{"st",r.st},{"why",r.why}});
      j["schedules"].push_back({{"id",s.id},{"action",s.action},{"kind",s.kind},{"target",s.target},{"time",s.time},{"date",s.date},
                                {"days",s.days},{"next",s.next},{"last",s.last},{"missed",s.missed},{"res",res}});
    }
  }
  std::lock_guard<std::mutex> io(io_);
  std::string p=exe_dir()+"/machines.json", tmp=p+".tmp";
  {
    std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
    f<<j.dump(2,' ',false,json::error_handler_t::replace)<<'\n';
    if (!f) {log(lvl::err,"Cannot write "+tmp);return;}
  }
  if (!replace_file(tmp,p)) log(lvl::err,"Cannot replace "+p);
}

// ---------- agent sign-in (see README "Joining and keys") ----------
void core::agent_open(ix::WebSocket&ws,const std::string&ip) {
  if (banned(ip,"","")) {ws.close(); return;}
  std::string nonce=rand_hex(16);
  if (nonce.empty()) {
    log(lvl::err,"Cannot create agent challenge: secure random generation failed");
    ws.close();
    return;
  }
  bool at_limit=false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    size_t unauth_ip=0;
    for (const auto&entry:conns_) if (!entry.second.authed&&entry.second.ip==ip) ++unauth_ip;
    at_limit=conns_.size()>=512||unauth_ip>=5;
    if (!at_limit) {conn c; c.nonce=nonce; c.ip=ip; c.opened=now_ms(); conns_[&ws]=c;}
  }
  if (at_limit) {log(lvl::warn,"Agent connection limit reached for "+ip); ws.close(); return;}
  ws.send(json{{"type","hello"},{"nonce",nonce}}.dump());
}

void core::agent_msg(ix::WebSocket&ws,const std::string&ip,const std::string&txt) {
  try {
  json j=json::parse(txt,nullptr,false);
  if (j.is_discarded()||!j.is_object()) return;
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  std::string type=str("type");
  if (type.empty()) return;
  conn c;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()) return;
    c=it->second;
  }
  if (c.authed&&c.helper&&type!="rekeyed") return helper_msg(ws,ip,c.id,type,txt);
  if (c.authed) {
    if (type=="metrics") hmsg(ip,c.id,txt);
    else if (type=="head") {
      json cores=j.value("core",json());
      json ram=j.value("ram_tot_mb",json());
      std::string model=str("cpu_model");
      if (model.size()>200||!cores.is_number_unsigned()||!ram.is_number_unsigned()) return;
      uint64_t core_count=cores.get<uint64_t>();
      uint64_t ram_mb=ram.get<uint64_t>();
      if (core_count>32767||ram_mb>(uint64_t(1)<<40)) return;
      const bool locks=j.contains("locked")&&j["locked"].is_boolean();
      {
      std::lock_guard<std::mutex> lock(mu_);
      auto cn=conns_.find(&ws);
      if (cn!=conns_.end()) {cn->second.old=!j.contains("thumb"); cn->second.locks=locks; cn->second.blocks=j.contains("block")&&j["block"]==true; cn->second.files=j.contains("files")&&j["files"]==true?1:2; cn->second.fs=j.contains("fs")&&j["fs"]==true; cn->second.focus=j.contains("focus")&&j["focus"].is_string();}   // old: from before the card previews
      if (!removed_.count(c.id)) specs_[c.id]={model,static_cast<int16_t>(core_count),ram_mb,j.contains("remote")&&j["remote"]==true,j.contains("input")&&j["input"]==true,j.contains("block")&&j["block"]==true,j.contains("draw")&&j["draw"]==true,j.contains("focus")&&j["focus"].is_string()?str("focus").substr(0,200):"old"};
      }
      if (const std::string mac=str("mac");mac_ok(mac)) {
        if (banned("",c.id,mac)) {
          {std::lock_guard<std::mutex> lock(mu_); auto i=conns_.find(&ws); if (i!=conns_.end()) i->second.authed=false; if (!mah_.count(c.id)) specs_.erase(c.id);}
          ws.close(); return;
        }
        std::lock_guard<std::mutex> lock(mu_);
        if (!removed_.count(c.id)) {
          auto&v=macs_[c.id];
          if (v.empty()||v[0]!=mac) {
            v.erase(std::remove(v.begin(),v.end(),mac),v.end());
            v.insert(v.begin(),mac);
            if (v.size()>4) v.resize(4);
            addr_new_=true;
          }
        }
      }
      upd_head(ws,j);
      {std::lock_guard<std::mutex> lock(mu_); auto it=conns_.find(&ws); if (it!=conns_.end()) {it->second.desk=j.contains("desk")&&j["desk"]==true; it->second.look=j.contains("look")&&j["look"]==true; it->second.show=j.contains("show")&&j["show"]==true; it->second.poll=j.contains("poll")&&j["poll"]==true; it->second.work=j.contains("work")&&j["work"]==true; it->second.shot=j.contains("shot")&&j["shot"]==true; it->second.topo=j.contains("topo")&&j["topo"]==true; it->second.ai=j.contains("ai")&&j["ai"]==true;
        if (auto a=ai_ask_.find(c.id);a!=ai_ask_.end()&&now_ms()-a->second>60000) ai_ask_.erase(a);                  // somebody else may be signed in
        if (auto a=topo_ask_.find(c.id);a!=topo_ask_.end()&&now_ms()-a->second>60000) topo_ask_.erase(a);      // it may have moved
        it->second.periph=j.contains("periph")&&j["periph"]==true;
        const bool can=j.contains("autostart")&&j["autostart"]==true;
        if (it!=conns_.end()) it->second.autostart=can;
        if (can) {if (starts_[c.id].old) starts_.erase(c.id);} else {starts_[c.id]={}; starts_[c.id].old=true;}}}
      push_desk(c.id);
      push_blocks(c.id);
      push_focus(c.id);
      push_autostart(c.id);
      web_head(c.id,j.contains("web_setup")?j["web_setup"]:json());
      push_webset({c.id},false);
      push_files({c.id}); dev_push(c.id);
      if (locks) {
        std::string note,text=clean_message(str("lock_text"),note,MAX_LOCK_TEXT);
        sync_lock(ws,c.id,j["locked"].get<bool>(),true,note.empty()?text:"");
      }
    }
    else if (type=="show_state"||type=="show_ack") share_agent(ws,c.id,j);
    else if (type=="lock_state") {
      // the lock began or ended without this server asking for it just now
      if (!j.contains("on")||!j["on"].is_boolean()) return;
      const bool on=j["on"].get<bool>();
      std::string why=str("why");
      if (why.size()>200) why.resize(200);
      bool lost=false;
      if (!on) {
        std::lock_guard<std::mutex> lock(mu_);
        auto it=lock_.find(c.id);
        lost=it!=lock_.end()&&it->second;
        if (it!=lock_.end()) lock_.erase(it);
      } else sync_lock(ws,c.id,true,false);
      if (lost) {
        log(lvl::warn,"The lock of "+c.id+" ended on the computer"+(why.empty()?"":": "+why));
        if (auth_) auth_->audit(ip,"lock of "+c.id+" ended on the computer"+(why.empty()?"":" ("+why+")"));
      }
    }
    else if (type=="rekeyed") {
      bool ok=keys_->finish_rotation(c.id,c.nonce,str("sig"),now_ms());
      {std::lock_guard<std::mutex> lock(mu_); auto it=conns_.find(&ws); if (it!=conns_.end()) it->second.rekeying=false;}
      if (ok) {log(lvl::info,"Key rotated: "+c.id); if (auth_) auth_->audit(ip,"key of "+c.id+" rotated");}
      else log(lvl::warn,"Key rotation for "+c.id+" was not confirmed; the old key stays valid and it is tried again");
    }
    else if (type=="thumb_none") {
      std::lock_guard<std::mutex> lock(mu_);
      if (thumb_until_) {auto&b=thumbs_[c.id]; b.f=frame_t(); b.none=true; b.ver=0;}
    }
      else if (type=="stream_ack") {
        if (j.contains("ok")&&j["ok"].is_boolean()&&!j["ok"].get<bool>()) {
        {
          std::lock_guard<std::mutex> lock(mu_);
          noview_.insert(c.id); thumbs_.erase(c.id); watch_.erase(c.id); frames_.erase(c.id); frate_.erase(c.id);
        }
        log(lvl::info,c.id+" refuses viewing (--no-view)");
        if (auth_) auth_->audit(ip,"watch refused by agent "+c.id+" (no-view)");
      }
    }
    else if (type=="remote_state") {
      // passed on to the viewer, known fields only
      const std::string st=str("state");
      static const std::set<std::string> known={"on","paused","refused","failed","stat","control","screens","draw"};
      if (!known.count(st)) return;
      json o={{"type","remote_state"},{"state",st}};
      std::string why=str("why");
      if (!why.empty()) o["why"]=why.substr(0,200);
      for (const char*k:{"fps","kbps","limit","delay","held","cap","conv","enc"})
        if (j.contains(k)&&j[k].is_number_integer()) o[k]=j[k];
      if ((st=="on"||st=="screens")&&j.contains("screens")&&j["screens"].is_array()) {
        auto id_of=[](const json&x,const char*k){return x.contains(k)&&x[k].is_string()?x[k].get<std::string>().substr(0,rp::MAX_SCREEN_ID):std::string();};
        json a=json::array();
        for (const auto&s:j["screens"]) {
          if (a.size()>=rp::MAX_SCREENS) break;
          if (!s.is_object()||id_of(s,"id").empty()) continue;
          json e={{"id",id_of(s,"id")},{"main",s.contains("main")&&s["main"]==true}};
          for (const char*k:{"w","h"}) if (s.contains(k)&&s[k].is_number_unsigned()) e[k]=s[k];
          a.push_back(e);
        }
        o["screens"]=a;
        o["screen"]=id_of(j,"screen");
      }
      const bool ctl=j.contains("on")&&j["on"]==true;
      if (st=="control") o["on"]=ctl;
      std::shared_ptr<ix::WebSocket> view;
      std::string by;                            // who started or ended control
      int64_t held=0;
      {
        std::lock_guard<std::mutex> lock(mu_);
        auto it=remote_.find(c.id);
        if (it==remote_.end()||it->second.agent.get()!=&ws) return;
        view=it->second.view;
        if (st=="control"&&it->second.ctl!=ctl) {
          by=it->second.ip; held=steady_ms()-it->second.ctl_since;
          it->second.ctl=ctl; it->second.ctl_since=steady_ms();
        }
      }
      // that it happened is recorded, never what was typed
      if (!by.empty()&&auth_) auth_->audit(by,ctl?"remote control start "+c.id:"remote control stop "+c.id+" ("+std::to_string(held/1000)+" s)");
      view->send(o.dump(-1,' ',false,json::error_handler_t::replace));
      if (st=="refused"||st=="failed") {
        log(lvl::warn,"Full-resolution view of "+c.id+" "+st+(why.empty()?"":": "+why));
        if (auth_) auth_->audit(ip,"full-resolution view "+st+" by agent "+c.id+(why.empty()?"":": "+why));
      }
    }
    else if (type=="blocked") {
      // a blocked program was closed there, or could not be
      std::string note,app=clean_message(str("app"),note),why=clean_message(str("why"),note);
      for (std::string*x:{&app,&why}) {if (x->size()>200) x->resize(200); for (char&ch:*x) if (ch=='\n') ch=' ';}
      const int64_t n=now_ms();
      {
        std::lock_guard<std::mutex> lock(mu_);
        hit_t&h=hits_[c.id];
        if (n-h.since>60000) {h.since=n; h.n=0;}
        if (app.empty()||removed_.count(c.id)||++h.n>30) return;      // a pc cannot fill the log
        h.app=app; h.why=why; h.at=n; h.site=false;
      }
      if (auth_) auth_->audit(ip,"blocked on "+c.id+": "+app+(why.empty()?"":" (could not be closed: "+why+")"));
      this->note("block",c.id,app);
      log(why.empty()?lvl::info:lvl::warn,"Blocked on "+c.id+": "+app+(why.empty()?"":" could not be closed: "+why));
    }
    else if (type=="unfocused") {
      // a program was hidden there in focus mode, or could not be
      std::string note,app=clean_message(str("app"),note),why=clean_message(str("why"),note);
      for (std::string*x:{&app,&why}) {if (x->size()>200) x->resize(200); std::replace(x->begin(),x->end(),'\n',' ');}
      {
        std::lock_guard<std::mutex> lock(mu_);
        hit_t&h=hits_[c.id]; const int64_t n=now_ms();
        if (n-h.since>60000) {h.since=n; h.n=0;}
        if (app.empty()||removed_.count(c.id)||++h.n>30) return;
        if (!why.empty()) {h.app=app; h.why=why; h.at=n; h.site=false;}
      }
      if (auth_) auth_->audit(ip,"focus mode on "+c.id+": "+app+(why.empty()?" hidden":" could not be hidden: "+why));
    }
    else if (type=="event") pc_event(c.id,ip,str("kind"),str("what"),j.contains("at")&&j["at"].is_number_integer()?j["at"].get<int64_t>():0);
    else if (type=="update_get"||type=="update_done") upd_msg(ws,type,j);
    else if (type=="ask"||type=="ask_file"||type=="hand") chat_msg(ws,ip,type,j);
    else if (type=="vote") poll_vote(ws,j);
    else if (type=="hand_in") work_msg(ws,j);
    else if (type=="periph_state") dev_said(c.id,false,j);
    else if (type=="shot_no"&&j.contains("n")&&j["n"].is_number_unsigned()) {
      std::string note,why=clean_message(str("why"),note,200);
      if (shots_.came(j["n"].get<uint64_t>(),c.id,"",why,now_ms())) shot_ask();
    }
    else if (type=="autostart") {
      std::string note,why=clean_message(str("why"),note);
      if (why.size()>300) why.resize(300);
      std::replace(why.begin(),why.end(),'\n',' ');
      const bool on=j.contains("on")&&j["on"]==true;
      bool tell;
      {
        std::lock_guard<std::mutex> lock(mu_);
        if (removed_.count(c.id)) return;
        auto&s=starts_[c.id];
        tell=!why.empty()&&s.why!=why&&why!="own";
        s={false,on,why};
      }
      if (tell) log(lvl::warn,"The agent of "+c.id+(autostart_?" does not start by itself: ":" still starts by itself: ")+why);
    }
    else if (type=="web_setup_done") {
      std::string note,why=j.contains("ok")&&j["ok"]==true?"":clean_message(str("failed"),note);
      if (why.empty()&&!(j.contains("ok")&&j["ok"]==true)) why="failed";
      if (why.size()>300) why.resize(300);
      std::replace(why.begin(),why.end(),'\n',' ');
      web_head(c.id,j);
      {std::lock_guard<std::mutex> lock(mu_); auto&w=websets_[c.id]; w.failed=why; w.tried=true;}
      log(why.empty()?lvl::info:lvl::warn,c.id+(why.empty()?" is set up for the website filter":" could not be set up for the website filter: "+why));
      if (auth_) auth_->audit(ip,"website filter setup on "+c.id+": "+(why.empty()?"done":why));
    }
    else if (type=="file_get") {
      if (!j.contains("at")||!j["at"].is_number_unsigned()) return;
      {std::lock_guard<std::mutex> lock(mu_); if (removed_.count(c.id)) return;}
      const std::string p=out_.piece(c.id,false,str("f"),j["at"].get<uint64_t>(),now_ms());
      if (!p.empty()) ws.sendBinary(p);
    }
    else if (type=="file_done") {
      std::string why=j.contains("ok")&&j["ok"]==true?"":str("why").empty()?"failed":str("why");
      if (why.size()>200) why.resize(200);
      file_ended(c.id,false,str("f"),why);
    }
    else if (type=="fs_ack") {
      if (j.contains("n")&&j["n"].is_number_unsigned()) fs_came(ws,j["n"].get<uint64_t>(),{j.contains("ok")&&j["ok"]==true?200:502,str("why").substr(0,200),txt});
    }
    else if (type=="look_ack") {
      if (!j.contains("n")||!j["n"].is_number_unsigned()) return;
      const bool ok=j.contains("ok")&&j["ok"]==true&&j.contains("data")&&txt.size()<=2*1024*1024;
      if (ok&&j["data"].is_object()&&j["data"].contains("sw")) {
        {std::lock_guard<std::mutex> lock(mu_); if (removed_.count(c.id)) return;}
        inv_.set(c.id,j["data"],now_ms());
      }
      if (ok&&j["data"].is_object()&&j["data"].contains("ai")) {
        {std::lock_guard<std::mutex> lock(mu_); if (removed_.count(c.id)) return;}
        ai_.set(c.id,j["data"],now_ms()); return;
      }
      if (ok&&j["data"].is_object()&&j["data"].contains("topo")) {
        {std::lock_guard<std::mutex> lock(mu_); if (removed_.count(c.id)) return;}
        topo_.set(c.id,j["data"],now_ms()); return;
      }
      fs_came(ws,j["n"].get<uint64_t>(),{ok?200:502,str("why").substr(0,200),ok?j["data"].dump(-1,' ',false,json::error_handler_t::replace):""});
    }
    else if (type=="control_ack") {
      // the answer to a host-control command; only for a number we sent to this same computer
      if (!j.contains("n")||!j["n"].is_number_unsigned()||!j.contains("ok")||!j["ok"].is_boolean()) return;
      uint64_t n=j["n"].get<uint64_t>();
      std::string why=str("why");
      if (why.size()>200) why.resize(200);
      std::string data;
      if (j.contains("programs")&&j["programs"].is_array()&&txt.size()<=256*1024) data=j["programs"].dump(-1,' ',false,json::error_handler_t::replace);
      if (j.contains("text")&&j["text"]==true) data="text";   // the lock shows the message
      std::lock_guard<std::mutex> lock(mu_);
      auto it=ctl_wait_.find(n);
      if (it==ctl_wait_.end()||it->second!=c.id) return;
      ctl_ans_[n]={j["ok"].get<bool>(),why,data};
      ctl_cv_.notify_all();
    }
    return;
  }
  if (type!="join"&&type!="auth") return;     // nothing else counts before signing in
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()||++it->second.tries>3) return;   // a few tries per connection
  }
  // the answer stays on the connection (closing at once could overtake it); the agent
  // stops or joins again, and the tick thread closes connections still not signed in
  auto deny=[&](const std::string&why,const std::string&what){
    log(lvl::warn,what+" ("+ip+")");
    if (auth_) auth_->audit(ip,"agent refused: "+what);
    ws.send(json{{"type","denied"},{"why",why}}.dump());
  };
  std::string id=str("id");
  if (!history::safe_id(id)) return deny("bad_id","An agent without a valid id was refused");
  // the helper has its own key: the agent's, which the student could get at, opens nothing here
  const std::string pc=id;
  const bool helper=str("role")=="helper";
  if (banned("",pc,"")) {ws.close(); return;}      // no word about why: the agent goes on trying, and comes back when the ban is lifted
  if (helper) id=hp::key_id(id);
  std::string key;
  if (type=="join") {
    auto v=keys_->join(id,c.nonce,str("proof"),key);
    if (v==agent_keys::verdict::already_joined)
      return deny("already_joined",id+" tried to join again. If it is the same pc (reinstalled), revoke its key on the dashboard first");
    if (v==agent_keys::verdict::storage_error) return deny("storage_error","Could not save the new agent key for "+id);
    if (v!=agent_keys::verdict::ok) return deny("bad_join_key",id+" tried to join with a wrong join key");
    log(lvl::info,id+" joined and got its own key");
    if (auth_) auth_->audit(ip,helper?"helper of "+pc+" joined":"agent "+id+" joined");
  } else {
    auto v=keys_->auth(id,c.nonce,str("sig"));
    if (v==agent_keys::verdict::storage_error) return deny("storage_error","Could not save key rotation for "+id);
    if (v==agent_keys::verdict::not_joined) return deny("auth_failed",id+" is not joined (never joined, or its key was revoked)");
    if (v!=agent_keys::verdict::ok) return deny("auth_failed",id+" signed in with a wrong key");
  }
    bool resume=false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()) return;
    it->second.authed=true;
    it->second.id=id;
    it->second.helper=helper;
    noview_.erase(id);                        // the agent restarted; it may no longer use --no-view
    noctl_.erase(id);                         // nor --no-control
    resume=watch_.count(id)>0;                // the teacher is watching while the agent reconnects
  }
  if (type=="join") ws.send(json{{"type","welcome"},{"id",pc},{"key",key}}.dump());
  else ws.send(json{{"type","ok"},{"id",pc}}.dump());
  offer_rotation(ws,id);
  if (resume) send_stream(id,true,2,60,640);
  } catch (const std::exception&e) {
    log(lvl::warn,std::string("Ignored invalid agent message from ")+ip+": "+e.what());
  }
}

void core::offer_rotation(ix::WebSocket&ws,const std::string&id) {
  if (!keys_->rotation_due(id,now_ms())) return;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()||it->second.rekeying) return;
    it->second.rekeying=true;
  }
  std::string k=keys_->start_rotation(id);
  if (k.empty()) return;
  ws.send(json{{"type","rekey"},{"key",k}}.dump());
}
// binary screen frame from an agent. Dropped if not signed in, nobody watches, malformed or
// over the rate limit. Never throws
void core::agent_frame(ix::WebSocket&ws,const std::string&bin) {
  try {
    if (bin.size()>sp::HDR+sp::MAX_FRAME_BYTES) return;
    sp::Parsed p;
    if (!sp::parse(bin,p)) return;
    int64_t t=steady_ms();
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(&ws);
    if (it==conns_.end()||!it->second.authed) return;
    const std::string&id=it->second.id;
    if (removed_.count(id)) return;
    if (thumb_until_>t) {                     // for the card; a live view's frames serve it too
      thumb_t&b=thumbs_[id];
      if (b.none||!b.ver||t-b.f.ts>=900) {
        b.f.jpg=bin.substr(sp::HDR); b.f.ts=t; b.f.w=p.w; b.f.h=p.h;
        b.ver=++thumb_ver_; b.none=false;
      }
    }
    if (!watch_.count(id)) return;
    auto&dq=frate_[id];
    while (!dq.empty()&&t-dq.front().first>1000) dq.pop_front();
    if ((int)dq.size()>=sp::MAX_FRAMES_PER_SEC) return;
    dq.push_back({t,bin.size()});
    frame_t&f=frames_[id];                    // newest frame only, never written to disk
    f.jpg=bin.substr(sp::HDR); f.ts=t; f.seq=p.seq; f.w=p.w; f.h=p.h;
  } catch (...) {}
}

// asks every signed-in agent for a small picture, spread over the seconds in between. only
// while a dashboard shows its cards
void core::thumb_tick(int tick) {
  std::vector<std::pair<std::shared_ptr<ix::WebSocket>,bool>> to;
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  bool ended=false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!thumb_until_) return;
    if (steady_ms()>=thumb_until_) {thumb_until_=0; thumbs_.clear(); ended=true;}
  }
  if (ended) {if (auth_) auth_->audit("server","card previews stop"); return;}
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  {
    std::lock_guard<std::mutex> lock(mu_);
    std::map<std::string,std::shared_ptr<ix::WebSocket>> on;   // in a fixed order, for the spreading
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it!=conns_.end()&&it->second.authed&&!it->second.helper&&!removed_.count(it->second.id)&&!noview_.count(it->second.id)) on[it->second.id]=c;
    }
    thumb_every_=(int)on.size()<=sp::THUMB_MANY?sp::THUMB_S:sp::THUMB_MANY_S;
    int i=0;
    for (const auto&[id,c]:on) {
      auto t=thumbs_.find(id);
      bool have=t!=thumbs_.end()&&t->second.ver&&!t->second.none;
      if (!have||(i+tick)%thumb_every_==0) to.push_back({c,!have});
      i++;
    }
  }
  for (auto&[c,fresh]:to) c->send(json{{"type","thumb"},{"fresh",fresh}}.dump());
}

// all conditions in one place (known id, not no-view, viewer quota), then start or renew the lease
int core::may_watch(const std::string&id,bool&started) {
  std::lock_guard<std::mutex> lock(mu_);
  if (!mah_.count(id)||removed_.count(id)) return 404;
  if (noview_.count(id)) return 403;
  bool had=watch_.count(id)>0;
  if (!had&&(int)watch_.size()>=sp::MAX_VIEWERS) return 429;
  started=!had;
  watch_[id]=steady_ms()+sp::LEASE_MS;
  return 200;
}

// finds the agent the same way revoke_key() does: copy the shared_ptr under mu_, send outside it
void core::send_stream(const std::string&id,bool on,int fps,int q,int w) {
  std::vector<std::shared_ptr<ix::WebSocket>> to;
  if (wsr_) for (const auto&c:wsr_->getClients()) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(c.get());
    if (it!=conns_.end()&&it->second.authed&&it->second.id==id) to.push_back(c);
  }
  json j={{"type","stream"},{"on",on}};
  if (on) {j["fps"]=fps; j["q"]=q; j["w"]=w;}
  std::string s=j.dump();
  for (auto&x:to) x->send(s);
}
int core::send_to(const std::string&id,const std::string&msg) {
  std::vector<std::shared_ptr<ix::WebSocket>> to;
  if (wsr_) for (const auto&c:wsr_->getClients()) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(c.get());
    if (it!=conns_.end()&&it->second.authed&&it->second.id==id) to.push_back(c);
  }
  for (auto&x:to) x->send(msg);
  return (int)to.size();
}

// after signing in: the agent says whether it is locked (is). what the teacher wants wins; if
// this server does not know (it was restarted) it takes over what the agent says
void core::sync_lock(ix::WebSocket&ws,const std::string&id,bool is,bool tell,const std::string&text) {
  bool want=is;
  json m={{"type","control"},{"n",0}};
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=lock_.find(id);
    if (removed_.count(id)) want=false;
    else if (it!=lock_.end()) want=it->second;
    else if (is) {lock_[id]=true; lock_text_[id]=text;}
    if (!want&&!is&&it!=lock_.end()) lock_.erase(it);
    m["action"]=want?"lock_on":"lock_off";
    if (want&&!lock_text_[id].empty()) m["text"]=lock_text_[id];
  }
  if (tell&&want!=is) ws.send(m.dump());
}

std::vector<core::ctl_res> core::control(const std::vector<std::string>&ids,const std::string&action,const std::string&text) {
  const bool warn=action=="warn",msg=action=="message"||warn,on=action=="lock";
  const bool power=action=="shutdown"||action=="reboot"||action=="programs"||action=="installed"
    ||action=="launch"||action=="quit"||action=="quit_force"||action=="app_check"||action=="bookmark"||action=="sound"||action=="sound_set";   // no lock; text: which program
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  std::vector<ctl_res> out;
  std::set<std::string> seen;
  for (auto&id:ids) if (seen.insert(id).second) out.push_back({id,0,""});
  struct job {size_t i; uint64_t n; std::vector<std::shared_ptr<ix::WebSocket>> to; bool was;};
  std::vector<job> jobs;
  {
    std::lock_guard<std::mutex> lock(mu_);
    std::map<std::string,std::pair<std::vector<std::shared_ptr<ix::WebSocket>>,bool>> at;   // and: knows the lock
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it==conns_.end()||!it->second.authed) continue;
      auto&a=at[it->second.id];
      a.first.push_back(c);
      a.second=a.second||it->second.locks;
    }
    const int64_t t=steady_ms();
    for (size_t i=0;i<out.size();i++) {
      const std::string&id=out[i].id;
      int&st=out[i].st;
      if (!mah_.count(id)||removed_.count(id)) {st=404; continue;}
      auto a=at.find(id);
      auto l=lock_.find(id);
      const bool was=l!=lock_.end()&&l->second;
      if (action=="unlock"&&a==at.end()) {if (was) l->second=false; st=was?200:409; continue;}
      if (a==at.end()) {st=409; continue;}
      if (noctl_.count(id)) {st=403; continue;}
      if (!msg&&!power&&!a->second.second) {st=on?501:200; continue;}          // too old to be locked
      if ((msg&&!warn)||(on&&(!was||lock_text_[id]!=text))) {   // one per computer every 2 s; unlocking never waits
        int64_t&last=ctl_last_[id+(msg?" message":" lock")];
        if (last&&t-last<2000) {st=429; continue;}
        last=t;
      }
      if (!msg&&!power) lock_[id]=on;
      if (on) lock_text_[id]=text;
      const uint64_t n=++ctl_n_;
      ctl_wait_[n]=id;
      jobs.push_back({i,n,a->second.first,was});
    }
  }
  for (auto&j:jobs) {
    json m={{"type","control"},{"n",j.n},{"action",msg?"message":power?action:on?"lock_on":"lock_off"}};
    if (msg||((on||power)&&!text.empty())) m["text"]=text;
    const std::string s=m.dump();
    for (auto&x:j.to) x->send(s);
  }
  std::unique_lock<std::mutex> lock(mu_);
  ctl_cv_.wait_for(lock,std::chrono::seconds(4),[&]{
    return std::all_of(jobs.begin(),jobs.end(),[&](const job&j){return ctl_ans_.count(j.n)>0;});
  });
  for (auto&j:jobs) {
    ctl_res&r=out[j.i];
    auto a=ctl_ans_.find(j.n);
    if (a==ctl_ans_.end()) r.st=504;
    else if (a->second.ok) {r.st=200; r.data=a->second.data;}
    else {
      r.why=a->second.why;
      if (r.why=="no-control") {noctl_.insert(r.id); r.st=403;}
      else if (power&&r.why=="unknown action") {r.st=501; r.why.clear();}      // from before this
      else r.st=502;
    }
    ctl_wait_.erase(j.n);
    ctl_ans_.erase(j.n);
    if (msg||power) continue;
    if (on&&r.st==200&&!text.empty()&&r.data!="text") r.why="without the message: the agent there cannot show it";
    if (on&&r.st!=200&&(!j.was||r.st==502)) lock_.erase(r.id);   // it did not lock
    else if (!on&&r.st==200) lock_.erase(r.id);          // no answer: told again when it is back
  }
  return out;
}

std::string core::join_key() const {return keys_?keys_->join_key():std::string();}
std::string core::new_join_key() {
  if (!keys_) return std::string();
  std::string k=keys_->new_join_key();
  if (k.empty()) {log(lvl::err,"Could not save a new join key");return std::string();}
  log(lvl::info,"A new join key was created; the old key no longer works for new PCs");
  if (auth_) auth_->audit("server","new join key made");
  return k;
}
bool core::joined(const std::string&id) const {return keys_&&keys_->joined(id);}

bool core::has_password() const {return auth_&&auth_->has_password();}
std::string core::set_password(const std::string&pw,const std::string&who) {
  if (!auth_) return "not started";
  std::string name;
  std::string why=auth_->set_password(pw,name);
  if (why.empty()) {auth_->audit(who,"password of "+name+" set"); log(lvl::info,"Password of "+name+" set");}
  return why;
}

bool core::revoke_key(const std::string&id) {
  // its helper's too: whoever had the pc may have had both
  if (!keys_) return false;
  const bool a=keys_->revoke(id),h=keys_->revoke(hp::key_id(id));
  if (!a&&!h) return false;
  // disconnect it now; outside mu_, since closing calls back into the server
  std::vector<std::shared_ptr<ix::WebSocket>> drop;
  if (wsr_) for (const auto&c:wsr_->getClients()) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(c.get());
    if (it!=conns_.end()&&(it->second.id==id||it->second.id==hp::key_id(id))) drop.push_back(c);
  }
  for (auto&w:drop) w->close();
  log(lvl::info,"Key of "+id+" revoked; it must join again with the join key");
  return true;
}

// ---------- dashboard http (see README "Accounts, logins and the audit log") ----------
static std::string cookie_in(const std::string&c,const std::string&name) {
  for (size_t p=0;p<c.size();) {
    size_t e=c.find(';',p);
    std::string kv=c.substr(p,e==std::string::npos?std::string::npos:e-p);
    while (!kv.empty()&&kv[0]==' ') kv.erase(0,1);
    if (kv.rfind(name+"=",0)==0) return kv.substr(name.size()+1);
    if (e==std::string::npos) break;
    p=e+1;
  }
  return std::string();
}
static std::string cookie_of(const ix::HttpRequestPtr&rq,const std::string&name) {
  auto it=rq->headers.find("Cookie");
  return it==rq->headers.end()?std::string():cookie_in(it->second,name);
}

// ---- full-resolution view ----
// close codes the page knows: 4401 log in, 4404 unknown computer, 4409 already viewed by
// someone, 4410 computer disconnected, 4429 too many viewers
void core::view_open(const std::shared_ptr<ix::WebSocket>&ws,const std::string&ip,const std::string&uri,const std::string&cookie,const std::string&origin,const std::string&host) {
  std::string token=cookie_in(cookie,"ci_session");
  // the same login as every other request. the origin check keeps other sites' pages out
  // (browsers do not apply their usual cross-site rules to websockets)
  auth::who me;
  if (auth_&&origin=="https://"+host) me=auth_->session(token,now_ms());
  if (!me) {ws->close(4401,"login"); return;}
  const std::string by=me.name+" ("+ip+")";
  const std::string pre="/remote?id=";
  std::string id;
  if (uri.compare(0,pre.size(),pre)!=0||!url_dec(uri.substr(pre.size()),id)) {ws->close(4404,"unknown id"); return;}
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  int bad=0;
  std::shared_ptr<ix::WebSocket> agent;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!mah_.count(id)||removed_.count(id)) bad=4404;
    else if (remote_.count(id)) bad=4409;
    else if ((int)remote_.size()>=rp::MAX_SESSIONS) bad=4429;
    else {
      for (const auto&c:all) {
        auto it=conns_.find(c.get());
        if (it!=conns_.end()&&it->second.authed&&it->second.id==id) agent=c;
      }
      if (!agent) bad=4410;
      else {
        rview v;
        v.view=ws; v.agent=agent; v.ip=by; v.token=token; v.since=steady_ms();
        remote_[id]=v;
      }
    }
  }
  if (bad) {ws->close((uint16_t)bad,bad==4409?"already viewed":bad==4429?"too many viewers":bad==4410?"computer disconnected":"unknown id"); return;}
  auth_->audit(by,"full-resolution view start "+id);
  log(lvl::info,"Full-resolution view of "+id+" started");
  agent->send(json{{"type","remote"},{"on",true},{"fps",rp::FPS_DEF},{"kbps",rp::KBPS_DEF}}.dump());
}

void core::view_msg(ix::WebSocket&ws,const std::string&txt) {
  json j=json::parse(txt,nullptr,false);
  if (!j.is_object()||!j.contains("type")||!j["type"].is_string()) return;
  const std::string type=j["type"].get<std::string>();
  json o;
  if (type=="ack"&&j.contains("seq")&&j["seq"].is_number_unsigned()) o={{"type","remote_ack"},{"seq",j["seq"]}};
  else if (type=="key") o={{"type","remote_key"}};
  else if (type=="screen"&&j.contains("id")&&j["id"].is_string()&&j["id"].get<std::string>().size()<=rp::MAX_SCREEN_ID) o={{"type","remote_screen"},{"id",j["id"]}};
  else if (type=="ctl"&&j.contains("on")&&j["on"].is_boolean()) o={{"type","remote_ctl"},{"on",j["on"]}};
  else if (type=="in"&&j.contains("e")&&j["e"].is_array()&&j["e"].size()<=(size_t)rp::MAX_EVENTS) {
    for (const auto&e:j["e"]) {
      if (!e.is_array()||e.empty()||e.size()>3||!e[0].is_string()||e[0].get<std::string>().size()!=1) return;
      for (size_t i=1;i<e.size();i++) if (!e[i].is_number_integer()) return;
    }
    o={{"type","remote_in"},{"e",j["e"]}};
  }
  else if (type=="draw"&&j.contains("op")&&j["op"].is_string()) {
    // drawing on the student's screen: s(tart) id c w, p(oints) id p, u(ndo) id, c(lear)
    const std::string op=j["op"].get<std::string>();
    auto n=[&](const char*k,int64_t hi){return j.contains(k)&&j[k].is_number_integer()&&j[k].get<int64_t>()>=0&&j[k].get<int64_t>()<=hi;};
    o={{"type","remote_draw"},{"op",op}};
    if (op=="c") {}
    else if (!n("id",1<<30)) return;
    else if (op=="u") o["id"]=j["id"];
    else if (op=="s"&&n("w",100)&&j.contains("c")&&j["c"].is_string()&&j["c"].get<std::string>().size()==6) {o["id"]=j["id"]; o["w"]=j["w"]; o["c"]=j["c"];}
    else if (op=="p"&&j.contains("p")&&j["p"].is_array()&&j["p"].size()%2==0&&j["p"].size()<=1024) {
      for (const auto&v:j["p"]) if (!v.is_number_integer()||v.get<int64_t>()<0||v.get<int64_t>()>10000) return;
      o["id"]=j["id"]; o["p"]=j["p"];
    }
    else return;
  }
  else return;
  std::shared_ptr<ix::WebSocket> agent;
  std::string who,ip;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&[id,v]:remote_) if (v.view.get()==&ws) {
      agent=v.agent;
      if (type=="draw"&&!v.drew) {v.drew=true; who=id; ip=v.ip;}
    }
  }
  if (!who.empty()) auth_->audit(ip,"drawing on the screen of "+who);
  if (agent) agent->send(o.dump());
}

void core::view_end(const std::string&id,const ix::WebSocket*view,int code,const std::string&why) {
  rview v;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=remote_.find(id);
    if (it==remote_.end()||(view&&it->second.view.get()!=view)) return;
    v=it->second;
    remote_.erase(it);
  }
  if (code!=4410) v.agent->send(json{{"type","remote"},{"on",false}}.dump());
  int64_t s=(steady_ms()-v.since)/1000;
  if (v.ctl) auth_->audit(v.ip,"remote control stop "+id+" ("+std::to_string((steady_ms()-v.ctl_since)/1000)+" s)");
  auth_->audit(v.ip,"full-resolution view stop "+id+" ("+std::to_string(s)+" s, "+std::to_string(v.bytes/1000000)+" MB"+(why.empty()?"":", "+why)+")");
  log(lvl::info,"Full-resolution view of "+id+" ended");
  if (code) v.view->close((uint16_t)code,why);
}

void core::remote_frame(ix::WebSocket&ws,const std::string&bin) {
  std::shared_ptr<ix::WebSocket> view;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto c=conns_.find(&ws);
    if (c==conns_.end()||!c->second.authed) return;
    auto it=remote_.find(c->second.id);
    if (it==remote_.end()||it->second.agent.get()!=&ws) return;
    it->second.bytes+=bin.size();
    view=it->second.view;
  }
  // the agent waits for the browser's answers, so little piles up here; a browser that reads
  // nothing at all must still not fill the memory
  if (view->bufferedAmount()<32u*1024*1024) view->sendBinary(bin);
}

// ---- remote terminal ----
std::map<std::string,std::shared_ptr<ix::WebSocket>> core::helpers() {
  std::map<std::string,std::shared_ptr<ix::WebSocket>> m;
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  const std::string end=hp::key_id("");
  std::lock_guard<std::mutex> lock(mu_);
  for (const auto&c:all) {
    auto it=conns_.find(c.get());
    if (it!=conns_.end()&&it->second.authed&&it->second.helper) m[it->second.id.substr(0,it->second.id.size()-end.size())]=c;
  }
  return m;
}
// close codes as for the view; 4403: not an administrator
void core::term_open(const std::shared_ptr<ix::WebSocket>&ws,const std::string&ip,const std::string&uri,const std::string&cookie,const std::string&origin,const std::string&host) {
  const std::string token=cookie_in(cookie,"ci_session"),pre="/terminal?id=";
  auth::who me;
  if (auth_&&origin=="https://"+host) me=auth_->session(token,now_ms());
  if (!me) {ws->close(4401,"login"); return;}
  if (me.role<ADMIN) {
    auth_->audit(me.name+" ("+ip+")","not allowed: terminal");
    ws->close(4403,"administrators only"); return;
  }
  std::string id;
  if (uri.compare(0,pre.size(),pre)!=0||!url_dec(uri.substr(pre.size()),id)) {ws->close(4404,"unknown id"); return;}
  const auto hs=helpers();
  const auto h=hs.find(id);
  const std::string t=rand_hex(hp::SID/2);
  int bad=0;
  {
    std::lock_guard<std::mutex> lock(mu_);
    int here=0;
    for (const auto&[k,v]:terms_) here+=v.pc==id;
    if (!mah_.count(id)||removed_.count(id)) bad=4404;
    else if (h==hs.end()||t.size()!=hp::SID) bad=4410;
    else if (here>=hp::MAX_PC||(int)terms_.size()>=hp::MAX_ALL) bad=4429;
    else {rterm v; v.view=ws; v.helper=h->second; v.pc=id; v.by=me.name+" ("+ip+")"; v.user=me.name; v.token=token; if (auto c=conns_.find(h->second.get());c!=conns_.end()) v.keep=c->second.terms; terms_[t]=v;}
  }
  if (bad) {ws->close((uint16_t)bad,bad==4429?"too many terminals":bad==4410?"computer disconnected":"unknown id"); return;}
  h->second->send(json{{"type","accounts"},{"t",t}}.dump());
}
// from the browser: what is typed is binary, the rest is json
void core::term_msg(const ix::WebSocket&ws,const std::string&data,bool binary) {
  std::string t; rterm v;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto&[k,x]:terms_) if (x.view.get()==&ws) {t=k; v=x;}
  }
  if (t.empty()) return;
  if (binary) {
    if (v.asked&&data.size()<=hp::MAX_IN&&v.helper->bufferedAmount()<4u*1024*1024) v.helper->sendBinary(hp::pack(t,data.data(),data.size()));
    return;
  }
  if (data.size()>1024) return;
  const json j=json::parse(data,nullptr,false);
  if (!j.is_object()||!j.contains("type")||!j["type"].is_string()) return;
  auto num=[&](const char*k,int64_t most){return j.contains(k)&&j[k].is_number_unsigned()?(int64_t)std::min<uint64_t>(j[k].get<uint64_t>(),(uint64_t)most):(int64_t)0;};
  const std::string type=j["type"].get<std::string>();
  json o={{"t",t}};
  if (type=="open"&&!v.asked&&j.contains("account")&&j["account"].is_string()) {
    const std::string who=j["account"].get<std::string>();
    if (who.empty()||who.size()>256) return;
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto it=terms_.find(t);
      if (it==terms_.end()||it->second.asked) return;
      it->second.asked=true; it->second.account=who; it->second.since=steady_ms();
    }
    // recorded before anything can be typed
    auth_->audit(v.by,"terminal start "+v.pc+" as "+who);
    log(lvl::info,"Terminal on "+v.pc+" as "+who+" opened by "+v.by);
    o["type"]="term_open"; o["account"]=who; o["cols"]=num("cols",500); o["rows"]=num("rows",200); o["by"]=v.user; o["keep"]=v.keep;
  }
  // back to one that went on by itself. the helper knows whose it is
  else if (type=="attach"&&!v.asked&&v.keep&&j.contains("s")&&j["s"].is_string()&&j["s"].get<std::string>().size()==hp::SID) {
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto it=terms_.find(t);
      if (it==terms_.end()||it->second.asked) return;
      it->second.asked=true; it->second.since=steady_ms(); it->second.account="terminal "+j["s"].get<std::string>().substr(0,6);
    }
    auth_->audit(v.by,"terminal start "+v.pc+", back to terminal "+j["s"].get<std::string>().substr(0,6));
    o["type"]="term_attach"; o["s"]=j["s"]; o["by"]=v.user; o["cols"]=num("cols",500); o["rows"]=num("rows",200);
  }
  else if (type=="size"&&v.asked) {o["type"]="term_size"; o["cols"]=num("cols",500); o["rows"]=num("rows",200);}
  else if (type=="ack"&&v.asked) {o["type"]="term_ack"; o["n"]=num("n",1<<30);}
  else return;
  v.helper->send(o.dump(-1,' ',false,json::error_handler_t::replace));
}
// code 0: the browser is gone already
void core::term_end(const std::string&t,int code,const std::string&why) {
  rterm v;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=terms_.find(t);
    if (it==terms_.end()) return;
    v=it->second;
    terms_.erase(it);
  }
  if (code!=4410) v.helper->send(json{{"type",v.keep?"term_leave":"term_close"},{"t",t}}.dump());
  if (v.asked) {
    auth_->audit(v.by,"terminal stop "+v.pc+" as "+v.account+" ("+std::to_string((steady_ms()-v.since)/1000)+" s"+(why.empty()?"":", "+why)+(v.keep&&code!=4000?", it keeps running":"")+")");
    log(lvl::info,"Terminal on "+v.pc+(v.keep&&code!=4000?" left":" ended"));
  }
  if (code) v.view->close((uint16_t)code,why.substr(0,100));
}
void core::helper_msg(ix::WebSocket&ws,const std::string&,const std::string&id,const std::string&type,const std::string&txt) {
  const json j=json::parse(txt,nullptr,false);
  if (!j.is_object()) return;
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  const std::string pc=id.substr(0,id.size()-hp::key_id("").size());
  if (type=="can") {
    {std::lock_guard<std::mutex> lock(mu_); auto it=conns_.find(&ws); if (it!=conns_.end()&&j.contains("files")&&j["files"]==true) {it->second.files=1; it->second.fs=true; it->second.svc=j.contains("services")&&j["services"]==true; it->second.docker=j.contains("docker")&&j["docker"]==true; it->second.dmake=j.contains("docker_make")&&j["docker_make"]==true; it->second.terms=j.contains("terms")&&j["terms"]==true; it->second.sw=j.contains("install")&&j["install"]==true; it->second.periph=j.contains("periph")&&j["periph"]==true;}}
    upd_head(ws,j); dev_push(pc);
    return push_files({pc});
  }
  if (type=="update_get"||type=="update_done") return upd_msg(ws,type,j);
  if (type=="docker") {std::lock_guard<std::mutex> lock(mu_); if (auto it=conns_.find(&ws);it!=conns_.end()) it->second.docker=j.contains("on")&&j["on"]==true; return;}
  if (type=="docker_job") {dockjobs::end e; if (dock_.said(pc,j,now_ms(),e)) dock_ended(e); if (str("st")!="run") dock_tick(); return;}
  if (type=="docker_jobs") {std::vector<dockjobs::end> v; if (j.contains("list")) dock_.known(pc,j["list"],now_ms(),v); for (auto&e:v) dock_ended(e); return dock_tick();}
  if (type=="periph_state") return dev_said(pc,true,j);
  if (type=="fs_ack") {
    if (j.contains("n")&&j["n"].is_number_unsigned()) fs_came(ws,j["n"].get<uint64_t>(),{j.contains("ok")&&j["ok"]==true?200:502,str("why").substr(0,200),txt});
    return;
  }
  if (type=="file_get") {
    if (!j.contains("at")||!j["at"].is_number_unsigned()) return;
    const std::string p=out_.piece(pc,true,str("f"),j["at"].get<uint64_t>(),now_ms());
    if (!p.empty()) ws.sendBinary(p);
    return;
  }
  if (type=="sw_get") {
    if (!j.contains("at")||!j["at"].is_number_unsigned()) return;
    const std::string p=sw_.piece(pc,str("job"),j["at"].get<uint64_t>());
    if (!p.empty()) ws.sendBinary(p);
    return;
  }
  if (type=="sw_done") {
    software::end e;
    if (sw_.ended(pc,str("job"),j.contains("ok")&&j["ok"]==true?"":str("why").empty()?"failed":str("why").substr(0,500),str("note").substr(0,40),now_ms(),e)) sw_ended(e);
    return;
  }
  if (type=="file_done") return file_ended(pc,true,str("f"),j.contains("ok")&&j["ok"]==true?"":str("why").empty()?"failed":str("why").substr(0,200));
  if (!j.contains("t")||!j["t"].is_string()||txt.size()>256*1024) return;
  const std::string t=j["t"].get<std::string>();
  std::shared_ptr<ix::WebSocket> view;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=terms_.find(t);
    if (it==terms_.end()||it->second.helper.get()!=&ws) return;      // only its own terminals
    view=it->second.view;
  }
  auto say=[&](const json&o){view->send(o.dump(-1,' ',false,json::error_handler_t::replace));};
  if (type=="accounts"&&j.contains("list")&&j["list"].is_array()) {
    json a=json::array();
    for (const auto&x:j["list"])
      if (a.size()<200&&x.is_object()&&x.contains("name")&&x["name"].is_string())
        a.push_back({{"name",x["name"]},{"admin",x.contains("admin")&&x["admin"]==true},{"here",x.contains("here")&&x["here"]==true}});
    bool keep; {std::lock_guard<std::mutex> lock(mu_); auto it=terms_.find(t); keep=it!=terms_.end()&&it->second.keep;}
    say({{"type","accounts"},{"list",a},{"keep",keep}});
  }
  else if (type=="term_on") {
    json o={{"type","on"}};
    if (j.contains("s")&&j["s"].is_string()) o["s"]=j["s"].get<std::string>().substr(0,hp::SID);
    if (j.contains("replay")&&j["replay"].is_number_unsigned()) o["replay"]=j["replay"];
    for (auto k:{"alt","over"}) if (j.contains(k)&&j[k]==true) o[k]=true;
    say(o);
  }
  else if (type=="term_end") {
    std::string note,why=j.contains("why")&&j["why"].is_string()?clean_message(j["why"].get<std::string>(),note):std::string();
    for (char&c:why) if (c=='\n') c=' ';
    say({{"type","end"},{"why",why}});
    term_end(t,4000,why);
  }
}
void core::helper_out(const ix::WebSocket&ws,const std::string&bin) {
  std::string t,d;
  if (!hp::unpack(bin,t,d)) return;
  std::shared_ptr<ix::WebSocket> view;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=terms_.find(t);
    if (it==terms_.end()||it->second.helper.get()!=&ws) return;
    view=it->second.view;
  }
  // the helper waits for the browser's answers; this is for one that does not keep to it
  if (view->bufferedAmount()<8u*1024*1024) view->sendBinary(d);
}

// a teacher's message for host control: control characters dropped (tabs become spaces,
// line breaks stay), trimmed, 1 to 500 characters. why is set when it cannot be used
static std::string clean_message(const std::string&in,std::string&why,size_t most) {
  std::string s;
  for (char ch:in) {
    unsigned char c=(unsigned char)ch;
    if (c=='\t') s+=' ';
    else if (c=='\n'||(c>=0x20&&c!=0x7f)) s+=ch;
  }
  size_t a=s.find_first_not_of(" \n"), b=s.find_last_not_of(" \n");
  s=a==std::string::npos?std::string():s.substr(a,b-a+1);
  size_t chars=0;
  for (unsigned char c:s) if ((c&0xC0)!=0x80) chars++;   // utf-8: count characters, not bytes
  if (s.empty()) why="empty message";
  else if (chars>most) why="too long ("+std::to_string(most)+" characters at most)";
  return s;
}

// a date and time of this computer's clock within the next 10 minutes
static bool soon(const std::string&date,const std::string&time) {
  std::tm t{}; std::istringstream in(date+" "+time);
  in>>std::get_time(&t,"%Y-%m-%d %H:%M");
  if (in.fail()) return false;
  t.tm_isdst=-1;
  const double s=std::difftime(std::mktime(&t),std::time(nullptr));
  return s>-60&&s<=600;
}
// who may do what: the lowest role for a path. what is not here is for administrators, so
// something new is never open by accident. the same table is in README "Accounts ..."
static int role_for(bool post,const std::string&path) {
  static const std::map<std::string,int> GET={{"/snapshot",TEACHER},{"/timeline",TEACHER},{"/history",TEACHER},{"/trend",TEACHER},{"/frame",TEACHER},{"/thumb",TEACHER},{"/files",TEACHER},{"/inventory",STAFF},{"/network",STAFF},{"/ai",STAFF},{"/monitors",STAFF},{"/monitor",STAFF},{"/software",STAFF},{"/polls",TEACHER},{"/works",TEACHER},{"/people",TEACHER},{"/comply",STAFF},{"/wear",STAFF},{"/help",TEACHER},{"/incidents",STAFF},{"/lessons",TEACHER},{"/layout.json",TEACHER}};
  static const std::map<std::string,int> POST={
    {"/logout",TEACHER},{"/password",TEACHER},
    {"/watch",TEACHER},{"/unwatch",TEACHER},{"/thumbs",TEACHER},{"/control",TEACHER},{"/programs",TEACHER},
    {"/file",TEACHER},{"/file/data",TEACHER},{"/file/cancel",TEACHER},{"/wake",TEACHER},
    {"/chat/get",TEACHER},{"/chat/say",TEACHER},{"/chat/file",TEACHER},{"/chat/clear",TEACHER},{"/chat/on",TEACHER},{"/chat/hand",TEACHER},
    {"/look",STAFF},{"/software/item",ADMIN},{"/software/new",ADMIN},{"/software/data",ADMIN},{"/software/delete",ADMIN},{"/software/run",STAFF},{"/software/cancel",STAFF},{"/maint",STAFF},{"/bookmark",ADMIN},{"/bookmark/delete",ADMIN},{"/bookmark/run",TEACHER},{"/template",TEACHER},{"/template/delete",TEACHER},{"/inventory/get",STAFF},{"/inventory/find",STAFF},{"/lesson/start",TEACHER},{"/lesson/pause",TEACHER},{"/lesson/end",TEACHER},{"/lesson/get",TEACHER},{"/lesson/delete",TEACHER},
    {"/network/ask",STAFF},{"/ai/ask",STAFF},{"/monitor/now",STAFF},{"/network/name",STAFF},{"/sound",TEACHER},{"/devices",TEACHER},{"/comply/rule",STAFF},{"/comply/delete",STAFF},{"/comply/ask",STAFF},{"/help/get",TEACHER},{"/help/set",TEACHER},{"/incident",STAFF},{"/incident/get",STAFF},{"/incident/set",STAFF},{"/shot",TEACHER},{"/shot/get",TEACHER},{"/shot/pic",TEACHER},{"/shot/end",TEACHER},{"/work",TEACHER},{"/work/get",TEACHER},{"/work/close",TEACHER},{"/work/remind",TEACHER},{"/work/file",TEACHER},{"/work/delete",TEACHER},
    {"/poll",TEACHER},{"/poll/end",TEACHER},{"/poll/delete",TEACHER},
    {"/group",TEACHER},{"/group/delete",TEACHER},{"/schedule",TEACHER},{"/schedule/delete",TEACHER},
    {"/focus",TEACHER},{"/focus/run",TEACHER},{"/focus/delete",TEACHER},
    {"/blocklist",STAFF},{"/blocklist/delete",STAFF},{"/blocklist/run",TEACHER},{"/meta",TEACHER},{"/layout.json",TEACHER},
    {"/forget",STAFF},{"/forget/forever",STAFF},{"/restore",STAFF},{"/revoke",STAFF},{"/fs",STAFF},{"/fs/read",STAFF},{"/webfilter",STAFF},{"/autostart",STAFF},{"/websetup",STAFF}};
  const auto&m=post?POST:GET;
  auto it=m.find(path);
  return it==m.end()?ADMIN:it->second;
}
// a request with a key: looked up in the table of operations, checked, and handed on as the request the dashboard would make
ix::HttpResponsePtr core::api_http(const ix::HttpRequestPtr&rq,const std::string&ip) {
  auto say=[&](int code,const char*msg,const json&b){ix::WebSocketHttpHeaders h; h["Content-Type"]="application/json"; h["Cache-Control"]="no-store"; h["X-Content-Type-Options"]="nosniff"; return std::make_shared<ix::HttpResponse>(code,msg,ix::HttpErrorCode::Ok,h,b.dump(-1,' ',false,json::error_handler_t::replace));};
  const int64_t now=now_ms(); api::keys::key k; std::string why; auto a=rq->headers.find("Authorization");
  if (a==rq->headers.end()||a->second.compare(0,7,"Bearer ")!=0) return say(401,"Unauthorized",{{"error","needs a key: Authorization: Bearer ci_..."}});
  if (!api_keys_.use(a->second.substr(7),ip,now,k,why)) {
    if (why=="many") return say(429,"Too Many Requests",{{"error","too many requests"},{"retry_s",1}});
    if (api_keys_.strike(ip,now)) auth_->audit(ip,why=="over"?"API key refused (its time is over)":"API key refused (not known)");
    return say(401,"Unauthorized",{{"error",why=="over"?"the time of this key is over":"this key is not known"}});
  }
  const auto v=auth_->accounts(); if (std::none_of(v.begin(),v.end(),[&](const auto&x){return x.name==k.by&&x.on&&x.role==ADMIN;})) return say(403,"Forbidden",{{"error","the account that made this key is no longer an administrator"}});
  const std::string path=rq->uri.substr(0,rq->uri.find('?')); const bool post=rq->method=="POST"; const std::string pre="/api/v1";
  if (path==pre||path==pre+"/") {
    json l=json::array(); for (auto&o:api::ops()) {const int need=role_for(!o.get(),o.path); if (need<=k.role&&o.k<=k.may) l.push_back(api::say(o,need));}
    return say(200,"OK",{{"ok",true},{"key",k.name},{"role",role_name(k.role)},{"may",k.may==api::READ?"read":k.may==api::CHANGE?"change":"destroy"},{"operations",l}});
  }
  const api::op*o=api::find(path.substr(pre.size()+1)); if (!o) return say(404,"Not Found",{{"error","no such operation"}});
  if (rq->method!=(o->k==api::READ?"GET":"POST")) return say(405,"Method Not Allowed",{{"error",std::string("use ")+(o->k==api::READ?"GET":"POST")}});
  const int need=role_for(!o->get(),o->path);
  const auth::who who{"API key "+k.name,k.role};
  if (o->k>k.may||k.role<need) {
    if (post) auth_->audit(who.name+" ("+ip+")",std::string("not allowed for this key: ")+o->name);
    return say(403,"Forbidden",{{"error",o->k>k.may?(o->k==api::CHANGE?"this key can only read":"this key is not allowed to do what can destroy work"):std::string("needs the role ")+role_name(need)}});
  }
  json in=json::object();
  if (post) {
    if (rq->body.size()>256*1024) return say(413,"Payload Too Large",{{"error","too large"}});
    in=rq->body.empty()?json::object():json::parse(rq->body,nullptr,false); if (!in.is_object()) return say(400,"Bad Request",{{"error","not a JSON object"}});
  } else for (size_t p=rq->uri.find('?');p!=std::string::npos;) {
    const size_t e=rq->uri.find('&',p+1); const std::string kv=rq->uri.substr(p+1,e==std::string::npos?e:e-p-1); p=e; if (kv.empty()) continue;
    const size_t q=kv.find('='); std::string n,x; if (q==std::string::npos||!url_dec(kv.substr(0,q),n)||!url_dec(kv.substr(q+1),x)) return say(400,"Bad Request",{{"error","bad address"}});
    const auto t=std::find_if(o->args.begin(),o->args.end(),[&](const api::arg&y){return n==y.name;}); if (t!=o->args.end()&&std::string(t->type)=="integer") {const json i=json::parse(x,nullptr,false); if (i.is_number_integer()) {in[n]=i; continue;}}
    in[n]=x;
  }
  std::string to; json body; why=api::inner(*o,in,to,body); if (!why.empty()) return say(400,"Bad Request",{{"error",why}});
  ix::WebSocketHttpHeaders h; h["Content-Type"]="application/json";
  auto got=http(std::make_shared<ix::HttpRequest>(to,o->get()?"GET":"POST",rq->version,o->get()?std::string():body.dump(-1,' ',false,json::error_handler_t::replace),h),ip,&who);
  if (got->statusCode!=200||!*o->take) return got;
  json r=json::parse(got->body,nullptr,false); return say(200,"OK",{{"ok",true},{o->take,r.is_object()&&r.contains(o->take)?r[o->take]:json()}});
}
ix::HttpResponsePtr core::http(ix::HttpRequestPtr rq,const std::string&ip,const auth::who*as) {
  if (!as&&(rq->uri=="/api/v1"||rq->uri.compare(0,8,"/api/v1/")==0||rq->uri.compare(0,8,"/api/v1?")==0)) return api_http(rq,ip);
  ix::WebSocketHttpHeaders head;
  // the page may not be framed by other sites, and the browser must not guess types
  head["X-Frame-Options"]="DENY";
  head["X-Content-Type-Options"]="nosniff";
  head["Referrer-Policy"]="no-referrer";
  head["Cache-Control"]="no-store";
  auto reply=[&](int code,const char*msg,const json&body){
    head["Content-Type"]="application/json";
    return std::make_shared<ix::HttpResponse>(code,msg,ix::HttpErrorCode::Ok,head,body.dump(-1,' ',false,json::error_handler_t::replace));
  };
  const std::string ck="ci_session";
  auto set_cookie=[&](const std::string&t){
    head["Set-Cookie"]=ck+"="+t+"; HttpOnly; Secure; SameSite=Strict; Path=/; Max-Age="+(t.empty()?"0":std::to_string(auth::MAX_MS/1000));
  };
  const std::string&u=rq->uri;
  const bool post=rq->method=="POST";
  int64_t now=now_ms();
  const std::string token=as?std::string():cookie_of(rq,ck);
  const auth::who who=as?*as:auth_->session(token,now);
  const bool in=(bool)who;
  const std::string by=who.name+" ("+ip+")";    // for the audit log

  // ---- open to everyone: the page, who am i, first set-up, login ----
  if (!post&&(u=="/"||u=="/index.html")) {
    std::queue<std::string> tried;
    std::string path=find_dash(tried);
    std::string by=path.empty()?std::string():read_f(path);
    if (by.empty()) return reply(404,"Not Found",{{"error","dashboard/index.html not found (run the server from the project folder)"}});
    head["Content-Type"]="text/html; charset=utf-8";
    return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,by);
  }
  if (!post&&u.rfind("/fonts/",0)==0) {
    // for computers without the dashboard's font. only these names, so nothing else can be read
    static const std::set<std::string> have={"IBMPlexSans-Regular","IBMPlexSans-SemiBold","IBMPlexSans-Bold","IBMPlexSansThai-Regular","IBMPlexSansThai-SemiBold","IBMPlexSansThai-Bold"};
    const std::string f=u.substr(7), ext=".woff2";
    std::string by;
    if (f.size()>ext.size()&&f.compare(f.size()-ext.size(),ext.size(),ext)==0&&have.count(f.substr(0,f.size()-ext.size()))) {
      std::queue<std::string> tried;
      const std::string path=find_dash(tried);
      if (!path.empty()) by=read_f(path.substr(0,path.rfind('/'))+"/fonts/"+f);
    }
    if (by.empty()) return reply(404,"Not Found",{{"error","no such font"}});
    head["Content-Type"]="font/woff2";
    head["Cache-Control"]="public, max-age=2592000";
    return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,by);
  }
  if (!post&&u=="/me") {
    json me={{"local",is_local(ip)},{"logged_in",in},{"setup_needed",!auth_->has_password()}};
    me["need_name"]=auth_->accounts().size()>1;
    if (in) {me["user"]=who.name; me["role"]=role_name(who.role);}
    if (who.role>=STAFF) {me["pin"]=pin(); me["join_key"]=join_key(); me["ip"]=ipvfour().net_ip; me["port"]=ws_port;}
    return reply(200,"OK",me);
  }
  if (!post&&(u=="/weblist"||u.rfind("/weblist?ca=",0)==0)) {
    // the guard on a student pc asks what is blocked there. no login: it only gets the list of
    // its own address, which the student can find out by trying
    const std::string v4=ip.rfind("::ffff:",0)==0?ip.substr(7):ip;
    if (!private_ip(v4)) return reply(403,"Forbidden",{{"error","local network only"}});
    bool focus=false; std::set<std::string> only;
    json l={{"sites",web_list(v4,focus,only)}};
    if (focus) l["only"]=only;
    if (u.size()>8) {
      // what it has: "?ca=<fingerprint>", and "&ff" while a firefox from before that is open
      const std::string q=u.substr(12);
      std::shared_ptr<webca> c; std::vector<std::pair<std::string,std::string>> seen;
      {std::lock_guard<std::mutex> lock(web_mu_); c=ca_; if (web_.running()) seen=web_.seen(v4);}
      if (c) l["ca"]=c->pem();
      // addresses of what is blocked now, for connections that are still open
      std::set<std::string> cut;
      auto in=[](const auto&v,const std::string&n){return std::any_of(v.begin(),v.end(),[&](const std::string&r){return sites::match(r,n);});};
      const std::set<std::string> no=l["sites"].get<std::set<std::string>>();
      for (auto&[at,name]:seen) if (cut.size()<2000&&(in(no,name)||(focus&&!sites::always(name)&&!in(only,name)))) cut.insert(at);
      l["cut"]=cut;
      std::lock_guard<std::mutex> lock(mu_);
      if (ca_seen_.size()<2000||ca_seen_.count(v4)) ca_seen_[v4]={q.substr(0,q.find('&')).substr(0,64),q.size()>3&&q.compare(q.size()-3,3,"&ff")==0,now_ms()};
    }
    return reply(200,"OK",l);
  }
  json j;
  if (post&&(u=="/file/data"||u=="/updates/data"||u=="/software/data")) {
    // a piece of a file. this type is not sent cross-site without asking first either
    auto ct=rq->headers.find("Content-Type");
    if (ct==rq->headers.end()||ct->second!="application/octet-stream") return reply(415,"Unsupported Media Type",{{"error","needs application/octet-stream"}});
    if (rq->body.size()>outbox::MAX_POST) return reply(413,"Payload Too Large",{{"error","too large"}});
  }
  else if (post) {
    // a json body only: a browser will not send that cross-site without asking first (cors)
    auto ct=rq->headers.find("Content-Type");
    if (ct==rq->headers.end()||ct->second.rfind("application/json",0)!=0) return reply(415,"Unsupported Media Type",{{"error","needs application/json"}});
    if (rq->body.size()>256*1024) return reply(413,"Payload Too Large",{{"error","too large"}});
    j=json::parse(rq->body,nullptr,false);
    if (j.is_discarded()||!j.is_object()) return reply(400,"Bad Request",{{"error","not a JSON object"}});
  }
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  if (post&&u=="/setup") {
    // the very first password: only from the server computer itself
    if (auth_->has_password()) return reply(409,"Conflict",{{"error","already set"}});
    if (!is_local(ip)) return reply(403,"Forbidden",{{"error","local only"}});
    std::string name;
    std::string why=auth_->set_password(str("password"),name);
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    auth_->audit(ip,"password of "+name+" set (first time, dashboard)");
    log(lvl::info,"Administrator password set");
    set_cookie(auth_->new_session(name));
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/login") {
    if (!auth_->has_password()) return reply(409,"Conflict",{{"error","setup"}});
    std::string why; int retry=0;
    const auth::who w=auth_->verify(ip,str("name"),str("password"),why,retry);
    if (!w) {
      if (why=="locked") {
        if (retry>0&&str("password").size()) {auth_->audit(ip,"login refused: locked out for "+std::to_string(retry)+" s"); note("login","",ip);}
        return reply(429,"Too Many Requests",{{"error","locked"},{"retry_s",retry}});
      }
      // which name only when there is one: people type passwords into the wrong box
      std::string name=auth::clean_name(str("name")); bool known=false;
      for (const auto&a:auth_->accounts()) known=known||a.name==name;
      auth_->audit(ip,known?"login failed (wrong password for "+name+")":name.empty()?"login failed (wrong password)":"login failed (no such name)");
      note("login","",ip);
      log(lvl::warn,"Dashboard login failed from "+ip);
      return reply(401,"Unauthorized",{{"error","wrong"}});
    }
    const std::string t=auth_->new_session(w.name);
    if (t.empty()) return reply(500,"Internal Server Error",{{"error","no random numbers"}});
    auth_->audit(w.name+" ("+ip+")",std::string("login (")+role_name(w.role)+")");
    set_cookie(t);
    return reply(200,"OK",{{"ok",true}});
  }

  // ---- everything below needs a login, and the role for it ----
  if (!in) return reply(401,"Unauthorized",{{"error","login"}});
  head["X-Role"]=role_name(who.role);         // the dashboard sees when an administrator changed it
  const std::string path=u.substr(0,u.find('?'));
  if (who.role<role_for(post,path)) {
    if (post) auth_->audit(by,"not allowed for this account: "+path.substr(0,60));
    return reply(403,"Forbidden",{{"error","role"}});
  }

  if (post&&u=="/logout") {
    auth_->logout(token);
    auth_->audit(by,"logout");
    set_cookie("");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/password") {
    std::string why; int retry=0;
    if (!auth_->verify(ip,who.name,str("old"),why,retry)) {
      auth_->audit(by,"password change refused (wrong current password)");
      return why=="locked"?reply(429,"Too Many Requests",{{"error",why},{"retry_s",retry}}):reply(403,"Forbidden",{{"error","wrong"}});
    }
    why=str("new").empty()?"too short":auth_->change(who.name,NOBODY,-1,str("new"),token);
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    auth_->audit(by,"password changed (other sessions logged out)");
    log(lvl::info,"Password of "+who.name+" changed");
    return reply(200,"OK",{{"ok",true}});
  }
  if (!post&&u=="/users") {
    json a=json::array();
    for (const auto&x:auth_->accounts()) a.push_back({{"name",x.name},{"role",role_name(x.role)},{"on",x.on},{"sessions",x.sessions}});
    return reply(200,"OK",{{"users",a}});
  }
  if (!post&&u=="/keys") {
    json a=json::array(); for (auto&k:api_keys_.all()) a.push_back({{"id",k.id},{"name",k.name},{"by",k.by},{"role",role_name(k.role)},{"may",k.may},{"made",k.made},{"until",k.until},{"last",k.last},{"ip",k.ip}});
    return reply(200,"OK",{{"ok",true},{"keys",a}});
  }
  if (post&&u=="/keys/delete") {
    api::keys::key k; if (!api_keys_.drop(str("key"),k)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"API key \""+k.name+"\" deleted"); return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/keys/add") {
    // the administrator's own password again, like for an account
    std::string why; int retry=0;
    if (!auth_->verify(ip,who.name,str("mine"),why,retry)) {auth_->audit(by,"API key refused (wrong password)"); return why=="locked"?reply(429,"Too Many Requests",{{"error",why},{"retry_s",retry}}):reply(403,"Forbidden",{{"error","wrong"}});}
    api::keys::key k; k.name=auth::clean_name(str("name")); k.role=role_of(str("role")); k.may=j.contains("may")&&j["may"].is_number_integer()?j["may"].get<int>():0; const int64_t days=j.contains("days")&&j["days"].is_number_integer()?j["days"].get<int64_t>():-1;
    if (!k.role||k.may<api::READ||k.may>api::DESTROY||days<0||days>3650) return reply(400,"Bad Request",{{"error","needs \"role\", \"may\" and \"days\""}});
    k.by=who.name; k.made=now; k.until=days?now+days*86400000:0; std::string t; why=api_keys_.add(k,t); if (!why.empty()) return reply(why=="cannot save"?500:400,"Error",{{"error",why}});
    auth_->audit(by,"API key \""+k.name+"\" made ("+role_name(k.role)+", "+(k.may==api::READ?"only reads":k.may==api::CHANGE?"can change":"can change and destroy")+(days?", "+std::to_string(days)+" days":", no end")+")");
    return reply(200,"OK",{{"ok",true},{"token",t},{"pin",pin()},{"ip",ipvfour().net_ip},{"port",http_port}});
  }
  if (post&&(u=="/users/add"||u=="/users/set"||u=="/users/delete")) {
    // the administrator's own password again: a browser left open must not be enough to make
    // an administrator
    std::string why; int retry=0;
    if (!auth_->verify(ip,who.name,str("mine"),why,retry)) {
      auth_->audit(by,"account change refused (wrong password)");
      return why=="locked"?reply(429,"Too Many Requests",{{"error",why},{"retry_s",retry}}):reply(403,"Forbidden",{{"error","wrong"}});
    }
    const std::string name=auth::clean_name(str("name")),pw=str("password"); const int role=role_of(str("role"));
    const bool self=name==who.name,off=j.contains("on")&&j["on"]==false;
    if (u=="/users/add") {
      why=auth_->add(name,role,pw);
      if (why.empty()) auth_->audit(by,"account "+name+" made ("+role_name(role)+")");
    } else if (u=="/users/delete") {
      why=self?"self":auth_->drop(name);
      if (why.empty()) auth_->audit(by,"account "+name+" deleted");
    } else {
      int was=NOBODY; bool on=true;
      for (const auto&x:auth_->accounts()) if (x.name==name) {was=x.role; on=x.on;}
      if (j.contains("role")&&!role) why="bad role";
      else if (self&&(off||(role&&role!=was))) why="self";
      else why=auth_->change(name,role,j.contains("on")&&j["on"].is_boolean()?!off:-1,pw,self?token:"");
      if (why.empty()) {
        std::string what;
        if (role&&role!=was) what+=std::string(", now ")+role_name(role);
        if (j.contains("on")&&j["on"].is_boolean()&&on==off) what+=off?", turned off":", turned on";
        if (!pw.empty()) what+=", new password";
        auth_->audit(by,"account "+name+" changed"+(what.empty()?"":":"+what.substr(1)));
      }
    }
    if (why=="unknown") return reply(404,"Not Found",{{"error",why}});
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    log(lvl::info,"Account "+name+(u=="/users/add"?" made":u=="/users/delete"?" deleted":" changed"));
    return reply(200,"OK",{{"ok",true}});
  }
  // bans: administrators only (role_for), and not among the operations for keys: lifted on the dashboard only
  if (!post&&u=="/bans") {
    json a=json::array(); for (auto&b:bans()) a.push_back({{"key",b.key},{"id",b.id},{"name",b.name},{"ip",b.ip},{"macs",b.macs},{"by",b.by},{"at",b.at},{"tried",b.tried}});
    return reply(200,"OK",{{"ok",true},{"bans",a}});
  }
  if (post&&(u=="/ban"||u=="/unban")) {
    ban b; const std::string why=u=="/ban"?ban_pc(str("id"),who.name,b):unban(str("key"),b);
    if (!why.empty()) return reply(why=="unknown"?404:409,"Error",{{"error",why}});
    std::string macs; for (auto&m:b.macs) macs+=(macs.empty()?"":", ")+m;
    auth_->audit(by,u=="/ban"?"banned "+b.id+" (IP "+(b.ip.empty()?"none":b.ip)+", MAC "+(macs.empty()?"none":macs)+")":"ban of "+b.id+" lifted");
    return reply(200,"OK",{{"ok",true},{"id",b.id},{"ip",b.ip},{"macs",b.macs}});
  }
  if (post&&u=="/forget/forever") {
    const std::string id=str("id"); if (!forget_forever(id).empty()) return reply(404,"Not Found",{{"error","unknown id"}});
    auth_->audit(by,"removed "+id+" for good"); return reply(200,"OK",{{"ok",true}});
  }
  if (post&&(u=="/forget"||u=="/restore"||u=="/meta"||u=="/revoke")) {
    std::string id=str("id"), why;
    if (id.empty()) return reply(400,"Bad Request",{{"error","needs {\"id\": \"...\"}"}});
    if (u=="/forget") why=forget(id);
    else if (u=="/restore") why=restore(id);
    else if (u=="/revoke") why=revoke_key(id)?"":"unknown";
    else why=set_meta(id,str("name"),str("desc"));
    if (why=="unknown") return reply(404,"Not Found",{{"error","unknown id"}});
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    if (u=="/forget") auth_->audit(by,"removed "+id+" from the dashboard");
    else if (u=="/restore") auth_->audit(by,"added "+id+" back");
    else if (u=="/revoke") auth_->audit(by,"revoked the key of "+id);
    else auth_->audit(by,"renamed "+id+" to \""+str("name")+"\", description \""+str("desc")+"\"");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/layout.json") {
    std::string why;
    if (!check_layout(j,why)) return reply(400,"Bad Request",{{"error",why}});
    std::string lp=exe_dir()+"/layout.json", tmp=lp+".tmp";
    {
      std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
      f<<fmt_layout(j);
      if (!f) return reply(500,"Internal Server Error",{{"error","cannot write "+tmp}});
    }
    if (!replace_file(tmp,lp)) return reply(500,"Internal Server Error",{{"error","cannot replace "+lp}});
    log(lvl::info,"Seat map saved: "+lp);
    auth_->audit(by,"seat map saved");
    return reply(200,"OK",{{"ok",true}});
  }
    if (post&&(u=="/watch"||u=="/unwatch")) {
    std::string id=str("id");
    if (id.empty()) return reply(400,"Bad Request",{{"error","needs {\"id\": \"...\"}"}});
    if (u=="/watch") {
      bool started=false;
      int stt=may_watch(id,started);
      if (stt==404) return reply(404,"Not Found",{{"error","unknown id"}});
      if (stt==403) return reply(403,"Forbidden",{{"error","no-view"}});
      if (stt==429) return reply(429,"Too Many Requests",{{"error","too many viewers"}});
      if (started) {                          // audit only the first request, not every 5 s
        send_stream(id,true,2,60,640);
        auth_->audit(by,"watch start "+id);
      }
      return reply(200,"OK",{{"ok",true}});
    }
    bool had=false;
    {
      std::lock_guard<std::mutex> lock(mu_);
      had=watch_.erase(id)>0; frames_.erase(id); frate_.erase(id);
    }
    if (had) {send_stream(id,false,0,0,0); auth_->audit(by,"watch stop "+id);}
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/thumbs") {
    // the dashboard shows its cards: keep the previews coming, and say which ones are new
    json ver=json::object(),none=json::array(),no=json::array(),old=json::array();
    bool started=false; int every;
    {
      std::lock_guard<std::mutex> lock(mu_);
      started=!thumb_until_;
      thumb_until_=steady_ms()+sp::THUMB_LEASE_MS;
      for (const auto&[id,b]:thumbs_) {if (b.none) none.push_back(id); else if (b.ver) ver[id]=b.ver;}
      for (const auto&id:noview_) no.push_back(id);
      for (const auto&[k,c]:conns_) if (c.authed&&c.old&&!thumbs_.count(c.id)) old.push_back(c.id);
      every=thumb_every_;
    }
    if (started) auth_->audit(by,"card previews start");
    return reply(200,"OK",{{"ok",true},{"every",every},{"ver",ver},{"none",none},{"refused",no},{"old",old}});
  }
  if (post&&(u=="/group"||u=="/group/delete")) {
    std::string id=str("id"), name=str("name"), why;
    if (u=="/group/delete") {
      for (auto&g:groups()) if (g.id==id) name=g.name;
      why=drop_group(id);
    } else {
      std::vector<std::string> ids;
      if (!j.contains("ids")||!j["ids"].is_array()||j["ids"].size()>1000) return reply(400,"Bad Request",{{"error","needs \"ids\""}});
      for (auto&x:j["ids"]) if (x.is_string()) ids.push_back(x.get<std::string>());
      std::string note;
      name=clean_message(name,note);
      for (char&ch:name) if (ch=='\n') ch=' ';
      why=set_group(id,name,ids);
    }
    if (why=="unknown") return reply(404,"Not Found",{{"error","unknown group"}});
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    auth_->audit(by,u=="/group"?"group \""+name+"\" saved":"group \""+name+"\" deleted");
    push_desk("");                           // a poll for this group
    push_focus();
    return reply(200,"OK",{{"ok",true},{"id",id}});
  }
  if (post&&u=="/schedule") {
    schedule s;
    s.id=str("id"); s.action=str("action"); s.kind=str("kind"); s.target=str("target"); s.time=str("time"); s.date=str("date");
    if (j.contains("days")&&j["days"].is_array()&&j["days"].size()<=7)
      for (auto&d:j["days"]) s.days.push_back(d.is_number_integer()?d.get<int>():-1);
    // teachers: only once and within the next minutes, which is "in a minute, with a warning".
    // plans for later are for it staff
    if (who.role<STAFF&&!(s.id.empty()&&s.days.empty()&&soon(s.date,s.time))) {
      auth_->audit(by,"not allowed for this account: schedule");
      return reply(403,"Forbidden",{{"error","role"}});
    }
    const std::string why=set_schedule(s);
    if (why=="unknown") return reply(404,"Not Found",{{"error",why}});
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    std::vector<std::string> ids; std::string who=s.target,when=s.date;
    pick(s.kind,s.target,ids,who);
    static const char*const day[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    for (int d:s.days) when+=(when.empty()?"every ":",")+std::string(day[d]);
    auth_->audit(by,"schedule "+s.id+" saved: "+s.action+" of "+who+", "+when+" "+s.time);
    return reply(200,"OK",{{"ok",true},{"id",s.id},{"next",s.next}});
  }
  if (post&&u=="/focus") {
    focus_list f; std::string note,bad;
    f.id=str("id"); f.kind=str("kind"); f.target=str("target");
    f.name=clean_message(str("name"),note); std::replace(f.name.begin(),f.name.end(),'\n',' ');
    f.mins=j.contains("mins")&&j["mins"].is_number_unsigned()&&j["mins"].get<uint64_t>()<=(uint64_t)focus_list::MOST?j["mins"].get<int>():-1;
    for (auto&[k,v]:{std::pair<const char*,std::vector<std::string>*>{"apps",&f.apps},{"sites",&f.sites}})
      if (j.contains(k)&&j[k].is_array()&&j[k].size()<=1000) for (auto&a:j[k]) if (a.is_string()) v->push_back(a.get<std::string>());
    const std::string why=set_focus(f,bad);
    if (!why.empty()) return reply(why=="unknown"?404:400,"Error",{{"error",why},{"app",bad}});
    std::vector<std::string> ids; std::string to=f.target,list;
    pick(f.kind,f.target,ids,to);
    for (auto*v:{&f.apps,&f.sites}) for (auto&a:*v) list+=(list.empty()?"":", ")+a;
    auth_->audit(by,"focus list \""+f.name+"\" for "+to+": "+list);
    return reply(200,"OK",{{"ok",true},{"id",f.id}});
  }
  if (post&&u=="/focus/run") {
    const bool on=j.contains("on")&&j["on"]==true;
    if (on&&(!j.contains("mins")||!j["mins"].is_number_unsigned()||j["mins"].get<uint64_t>()>(uint64_t)focus_list::MOST)) return reply(400,"Bad Request",{{"error","bad time"}});
    focus_list f;
    if (!run_focus(str("id"),on?j["mins"].get<int>():0,on,f).empty()) return reply(404,"Not Found",{{"error","unknown"}});
    std::vector<std::string> ids; std::string to=f.target;
    pick(f.kind,f.target,ids,to);
    auth_->audit(by,"focus mode \""+f.name+"\" "+(on?"on for "+to+(f.mins?", "+std::to_string(f.mins)+" minutes":""):"ended for "+to));
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/focus/delete") {
    std::string name;
    for (auto&f:focus_lists()) if (f.id==str("id")) name=f.name;
    if (!drop_focus(str("id")).empty()) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"focus list \""+name+"\" deleted");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/blocklist") {
    blocklist b;
    std::string note,bad;
    b.id=str("id"); b.kind=str("kind"); b.target=str("target"); b.on=!j.contains("on")||j["on"]!=false;
    b.name=clean_message(str("name"),note);
    for (char&ch:b.name) if (ch=='\n') ch=' ';
    if (j.contains("apps")&&j["apps"].is_array()&&j["apps"].size()<=1000)
      for (auto&a:j["apps"]) if (a.is_string()) b.apps.push_back(a.get<std::string>());
    if (j.contains("sites")&&j["sites"].is_array()&&j["sites"].size()<=1000)
      for (auto&a:j["sites"]) if (a.is_string()) b.sites.push_back(a.get<std::string>());
    const std::string why=set_blocklist(b,bad);
    if (why=="unknown") return reply(404,"Not Found",{{"error",why}});
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why},{"app",bad}});
    std::vector<std::string> ids; std::string who=b.target,list;
    pick(b.kind,b.target,ids,who);
    for (auto*v:{&b.apps,&b.sites}) for (auto&a:*v) list+=(list.empty()?"":", ")+a;
    auth_->audit(by,"block list \""+b.name+"\" "+(b.on?"on":"off")+" for "+who+": "+list);
    return reply(200,"OK",{{"ok",true},{"id",b.id},{"apps",b.apps},{"sites",b.sites}});
  }
  if (post&&u=="/blocklist/run") {           // a list that is there already, on or off: teachers too
    if (!j.contains("on")||!j["on"].is_boolean()) return reply(400,"Bad Request",{{"error","needs \"on\""}});
    for (auto&x:blocklists()) if (x.id==str("id")) {
      blocklist b=x; std::string bad;
      b.on=j["on"].get<bool>();
      const std::string why=set_blocklist(b,bad);
      if (!why.empty()) return reply(why=="unknown"?404:400,"Error",{{"error",why},{"app",bad}});
      std::vector<std::string> ids; std::string to=b.target;
      pick(b.kind,b.target,ids,to);
      auth_->audit(by,"block list \""+b.name+"\" "+(b.on?"on":"off")+" for "+to);
      return reply(200,"OK",{{"ok",true}});
    }
    return reply(404,"Not Found",{{"error","unknown"}});
  }
  if (post&&u=="/notify") {
    const std::string kind=str("kind"); const bool on=j.contains("on")&&j["on"]==true;
    if (!set_notify(kind,on)) return reply(400,"Bad Request",{{"error","unknown kind"}});
    auth_->audit(by,"notification \""+kind+"\" "+(on?"on":"off"));
    return reply(200,"OK",{{"ok",true},{"notify",notify()}});
  }
  if (post&&u=="/webfilter") {
    const bool on=j.contains("on")&&j["on"]==true;
    const std::string dns=str("dns"),why=set_web(on,dns);
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    push_focus();                            // the students are told which websites
    if (on) push_webset({},false,true);
    auth_->audit(by,std::string("website filter ")+(on?"on":"off")+(dns.empty()?"":", real dns "+dns));
    const web_state w=web();
    return reply(200,"OK",{{"ok",true},{"web",web_json(w)}});
  }
  if (post&&u=="/autostart") {
    if (!j.contains("on")||!j["on"].is_boolean()) return reply(400,"Bad Request",{{"error","needs \"on\""}});
    autostart_=j["on"].get<bool>();
    save_meta();
    auth_->audit(by,std::string("agents start by themselves: ")+(autostart_?"on":"off"));
    push_autostart("");
    return reply(200,"OK",{{"ok",true},{"autostart",autostart_.load()}});
  }
  if (post&&u=="/webcert") {                 // administrators: a new key for the blocked page, or none
    if (!j.contains("on")||!j["on"].is_boolean()) return reply(400,"Bad Request",{{"error","on is missing"}});
    const bool on=j["on"]==true,had=web().ca_until>0;
    if (!on&&!had) return reply(200,"OK",{{"ok",true},{"web",web_json(web())}});
    const std::string why=set_webca(on);
    if (!why.empty()) {log(lvl::err,"Blocked page: "+why); return reply(500,"Internal Server Error",{{"error","failed"},{"why",why}});}
    auth_->audit(by,!on?"blocked page certificate removed, its key deleted":had?"blocked page certificate replaced, the old key deleted":"blocked page certificate made: student computers will trust it");
    return reply(200,"OK",{{"ok",true},{"web",web_json(web())}});
  }
  if (post&&u=="/websetup") {                // again, for one computer or all
    const std::string id=str("id");
    if (id.empty()&&!(j.contains("all")&&j["all"]==true)) return reply(400,"Bad Request",{{"error","unknown target"}});
    {std::lock_guard<std::mutex> lock(web_mu_); if (!web_.running()) return reply(409,"Conflict",{{"error","off"}});}
    const int n=push_webset(id.empty()?std::vector<std::string>{}:std::vector<std::string>{id},true);
    if (!n) return reply(409,"Conflict",{{"error","none"}});
    auth_->audit(by,"website filter setup of "+(id.empty()?std::to_string(n)+" computers":id)+" started");
    return reply(200,"OK",{{"ok",true},{"n",n}});
  }
  if (post&&u=="/blocklist/delete") {
    const std::string id=str("id");
    std::string name;
    for (auto&b:blocklists()) if (b.id==id) name=b.name;
    if (!drop_blocklist(id).empty()) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"block list \""+name+"\" deleted");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/programs") {
    // what is open on one computer, to pick from for a block list
    const std::string id=str("id");
    const std::vector<ctl_res> res=control({id},"programs","");
    const ctl_res r=res.empty()?ctl_res{id,404,""}:res[0];
    if (r.st!=404) auth_->audit(by,"list of open programs on "+id+" ("+ctl_say(r)+")");
    if (r.st!=200) return reply(r.st,"Error",{{"error","failed"},{"why",r.why}});
    json list=json::parse(r.data,nullptr,false);
    return reply(200,"OK",{{"ok",true},{"programs",list.is_array()?list:json::array()}});
  }
  if (post&&u=="/file") {
    // a new file for one computer ("id"), a group ("group") or all of them ("all"); its bytes follow
    const std::string id=str("id"),gid=str("group");
    const bool all=j.contains("all")&&j["all"]==true;
    if (!j.contains("size")||!j["size"].is_number_unsigned()||(id.empty()&&gid.empty()&&!all)) return reply(400,"Bad Request",{{"error","needs \"name\", \"size\", and \"id\", \"group\" or \"all\""}});
    std::vector<std::string> ids; std::string to,f;
    if (!pick(!id.empty()?"pc":all?"all":"group",!id.empty()?id:gid,ids,to)) return reply(404,"Not Found",{{"error","unknown group"}});
    if (!id.empty()) {
      std::lock_guard<std::mutex> lock(mu_);
      if (!mah_.count(id)||removed_.count(id)) return reply(404,"Not Found",{{"error","unknown id"}});
    }
    const std::string dir=str("dir"); const bool full=j.contains("full")&&j["full"]==true;
    if (!dir.empty()||full) {                  // from the file manager
      if (who.role<(full?ADMIN:STAFF)) {auth_->audit(by,"not allowed for this account: file manager"); return reply(403,"Forbidden",{{"error","role"}});}
      if (dir.empty()||id.empty()||dir.size()>4000) return reply(400,"Bad Request",{{"error","needs \"id\" and \"dir\""}});
      const fs_ans a=fs_ask(id,full,{{"op","check"},{"path",dir}},5000);
      if (a.st!=200) return reply(a.st,"Error",{{"error","failed"},{"why",a.why}});
      to+=" into "+dir.substr(0,500)+(full?" with full rights":"");
    }
    const uint64_t size=j["size"].get<uint64_t>();
    const std::string why=out_.make(who.name,str("name"),size,to,ids,now,f,dir,full);
    if (!why.empty()) return reply(why=="disk"?507:400,"Error",{{"error",why}});
    auth_->audit(by,"file \""+fp::safe_name(str("name"))+"\" ("+size_say(size)+") to "+to);
    if (!size) push_files(ids);
    return reply(200,"OK",{{"ok",true},{"f",f}});
  }
  if (post&&u=="/file/data") {
    auto h=[&](const char*k){auto i=rq->headers.find(k); return i==rq->headers.end()?std::string():i->second;};
    const std::string f=h("X-File"),a=h("X-At");
    if (a.empty()||a.size()>15||a.find_first_not_of("0123456789")!=std::string::npos) return reply(400,"Bad Request",{{"error","needs X-File and X-At"}});
    uint64_t have=0; bool ready=false;
    const std::string why=out_.data(f,who.name,std::stoull(a),rq->body,now,have,ready);
    if (!why.empty()) return reply(why=="unknown"?404:why=="at"?409:why=="disk"?507:400,"Error",{{"error",why},{"have",have}});
    if (ready) for (auto&x:out_.list()) if (x.id==f) {std::vector<std::string> ids; for (auto&t:x.to) ids.push_back(t.first); push_files(ids);}
    return reply(200,"OK",{{"ok",true},{"have",have}});
  }
  if (post&&u=="/file/cancel") {
    outbox::file f;
    if (!out_.cancel(str("f"),who.name,who.role>=STAFF,f)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"file \""+f.name+"\" to "+f.who+" cancelled");
    file_result(f);
    std::vector<std::string> ids; for (auto&t:f.to) ids.push_back(t.first);
    push_files(ids);
    return reply(200,"OK",{{"ok",true}});
  }
  if (!post&&u=="/files") {
    json l=json::array();
    for (auto&f:out_.list()) {
      if (!f.dir.empty()&&who.role<(f.full?ADMIN:STAFF)) continue;
      int done=0,run=0; uint64_t got=0; json bad=json::array();
      for (auto&[id,t]:f.to) {
        if (t.st==1) {done++; got+=f.size;}
        else if (t.st==2) {if (bad.size()<100) bad.push_back({{"id",id},{"why",t.why}});}
        else {got+=t.at; run+=t.last&&now-t.last<10000;}
      }
      l.push_back({{"f",f.id},{"name",f.name},{"size",f.size},{"have",f.have},{"by",f.by},{"who",f.who},{"at",f.made},{"all",f.to.size()},{"done",done},
        {"dir",f.dir},{"full",f.full},{"run",run},{"got",got},{"bad",bad},{"ready",f.ready},{"over",f.over},{"off",f.off},{"mine",f.by==who.name||who.role>=STAFF}});
    }
    return reply(200,"OK",{{"files",l}});
  }
  if (post&&(u=="/fs"||u=="/fs/read")) {
    // the file manager: looks at and changes files on one computer, with the student's rights or
    // ("full", administrators only) with all rights through the helper
    const std::string id=str("id"),op=u=="/fs"?str("op"):"read",path=str("path");
    const bool full=j.contains("full")&&j["full"]==true;
    if (full&&who.role<ADMIN) {auth_->audit(by,"not allowed for this account: file manager with full rights"); return reply(403,"Forbidden",{{"error","role"}});}
    static const std::set<std::string> OPS={"list","read","mkdir","rename","delete","copy","move"};
    if (id.empty()||!OPS.count(op)||path.size()>4000||(u=="/fs"&&op=="read")) return reply(400,"Bad Request",{{"error","needs \"id\" and a known \"op\""}});
    json m={{"op",op},{"path",path}};
    for (const char*k:{"name","to"}) if (!str(k).empty()) m[k]=str(k);
    std::string what;
    if (j.contains("paths")) {
      if (!j["paths"].is_array()||j["paths"].empty()||j["paths"].size()>1000) return reply(400,"Bad Request",{{"error","bad paths"}});
      size_t k=0;
      for (auto&x:j["paths"]) {
        if (!x.is_string()) return reply(400,"Bad Request",{{"error","bad paths"}});
        if (k++<20) what+=(what.empty()?"\"":", \"")+x.get<std::string>().substr(0,300)+"\"";
      }
      if (k>20) what+=" and "+std::to_string(k-20)+" more";
      m["paths"]=j["paths"];
    }
    const uint64_t at=j.contains("at")&&j["at"].is_number_unsigned()?j["at"].get<uint64_t>():0;
    if (op=="read") m["at"]=at;
    const fs_ans a=fs_ask(id,full,m,op=="list"||op=="read"?15000:30000);
    json got=a.raw?json::object():json::parse(a.data,nullptr,false);
    if (!got.is_object()) got=json::object();
    // looking around is logged once, when the window opens; every change and download is
    const std::string on=" on "+id+(full?" with full rights":"");
    const size_t bad=got.contains("bad")&&got["bad"].is_array()?got["bad"].size():0;
    const std::string end=a.st==200?(bad?" ("+std::to_string(bad)+" did not work)":""):" ("+(a.why.empty()?"failed":a.why)+")";
    std::string say;
    if (op=="list") {if (path.empty()) say="opened"+on;}
    else if (op=="read") {if (!at) say="download of \""+path+"\""+on;}
    else if (op=="mkdir") say="new folder \""+str("name")+"\" in \""+path+"\""+on;
    else if (op=="rename") say="\""+path+"\" renamed to \""+str("name")+"\""+on;
    else say=(op=="delete"?"deleted ":op=="copy"?"copied ":"moved ")+what+(op=="delete"?"":" to \""+str("to")+"\"")+on;
    if (!say.empty()&&a.st!=404) auth_->audit(by,"files: "+say+end);
    if (a.st!=200) return reply(a.st,"Error",{{"error","failed"},{"why",a.why}});
    if (op=="read") {
      if (!a.raw||a.data.size()<16) return reply(502,"Error",{{"error","failed"},{"why","bad answer"}});
      auto num=[&](size_t i){uint64_t v=0; for (size_t k=0;k<8;k++) v=v<<8|(unsigned char)a.data[i+k]; return v;};
      head["Content-Type"]="application/octet-stream";
      head["X-Size"]=std::to_string(num(0)); head["X-Time"]=std::to_string(num(8));
      return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,a.data.substr(16));
    }
    got.erase("type"); got.erase("n");
    return reply(200,"OK",got);
  }
  if (post?(u=="/update"||u=="/updates/new"||u=="/updates/data"||u=="/updates/delete"):u=="/updates") return upd_http(u,post,rq,j,ip,by,who.name,reply);
  if (u=="/software"&&!post) return reply(200,"OK",sw_.say());
  if (post&&u=="/software/new") {
    std::string f; const std::string why=!j.contains("size")||!j["size"].is_number_unsigned()?"size":sw_.begin(who.name,str("name"),j["size"].get<uint64_t>(),f);
    if (!why.empty()) return reply(why=="disk"?507:400,"Error",{{"error",why}});
    return reply(200,"OK",{{"ok",true},{"f",f}});
  }
  if (post&&u=="/software/data") {
    auto h=[&](const char*k){auto i=rq->headers.find(k); return i==rq->headers.end()?std::string():i->second;};
    const std::string a=h("X-At");
    if (a.empty()||a.size()>12||a.find_first_not_of("0123456789")!=std::string::npos) return reply(400,"Bad Request",{{"error","needs X-File and X-At"}});
    uint64_t have=0; bool ready=false;
    const std::string why=sw_.data(who.name,h("X-File"),std::stoull(a),rq->body,have,ready);
    if (!why.empty()) return reply(why=="unknown"?404:why=="at"?409:why=="disk"?507:400,"Error",{{"error",why},{"have",have}});
    return reply(200,"OK",{{"ok",true},{"have",have},{"ready",ready}});
  }
  if (post&&u=="/software/item") {
    software::item i; std::string why;
    i.id=str("id"); i.kind=str("kind"); i.win=str("win"); i.lin=str("lin"); i.args=str("args").substr(0,500);
    i.name=clean_message(str("name"),why,60); std::replace(i.name.begin(),i.name.end(),'\n',' ');
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"no name":"too long"}});
    i.match=str("match").empty()?i.name:clean_message(str("match"),why,100);
    if (i.kind!="pkg"&&i.kind!="file") return reply(400,"Bad Request",{{"error","bad kind"}});
    for (unsigned char c:i.args) if (c<32) return reply(400,"Bad Request",{{"error","bad arguments"}});
    if (i.kind=="pkg") {
      if (i.win.empty()&&i.lin.empty()) return reply(400,"Bad Request",{{"error","no package"}});
      for (const std::string&x:{i.win,i.lin}) if (!x.empty()&&(x.size()>120||!std::isalnum((unsigned char)x[0])||x.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+._:@/-")!=std::string::npos)) return reply(400,"Bad Request",{{"error","bad package"}});
    }
    // the password again: it will run on the computers with full rights
    why.clear(); int retry=0;
    if (!auth_->verify(ip,who.name,str("mine"),why,retry)) {
      auth_->audit(by,"software not saved (wrong password)");
      return why=="locked"?reply(429,"Too Many Requests",{{"error",why},{"retry_s",retry}}):reply(403,"Forbidden",{{"error","wrong"}});
    }
    why=sw_.set(i,str("f"));
    if (!why.empty()) return reply(why=="unknown"?404:why=="disk"?507:400,"Error",{{"error",why}});
    auth_->audit(by,"software \""+i.name+"\" saved: "+(i.kind=="file"?i.file+" ("+size_say(i.size)+", sha-256 "+i.sha.substr(0,16)+")"+(i.args.empty()?"":" "+i.args):(i.win.empty()?"":"winget "+i.win+" ")+(i.lin.empty()?"":"package "+i.lin)));
    return reply(200,"OK",{{"ok",true},{"id",i.id}});
  }
  if (post&&u=="/software/delete") {
    std::string name; if (!sw_.drop(str("id"),name)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"software \""+name+"\" deleted from the list");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/software/run") {
    // "item", or "name" as in the inventory to remove it; "ids", "group" or "all"; at once, or at "date" and "time"
    software::job x; x.op=str("op"); x.by=who.name; x.made=x.at=now;
    if (x.op!="install"&&x.op!="remove") return reply(400,"Bad Request",{{"error","needs \"op\""}});
    if (!str("item").empty()) {
      if (!sw_.find(str("item"),x.it)) return reply(404,"Not Found",{{"error","unknown"}});
      if (x.op=="remove"&&x.it.kind=="file") return reply(400,"Bad Request",{{"error","by name"}});    // as the inventory calls it
    } else {
      if (x.op!="remove"||str("name").empty()||str("name").size()>200) return reply(400,"Bad Request",{{"error","needs \"item\""}});
      x.it.kind="name"; x.it.name=str("name");
    }
    if (!str("date").empty()) {
      std::tm tm{}; std::istringstream in(str("date")+" "+str("time")); in>>std::get_time(&tm,"%Y-%m-%d %H:%M"); tm.tm_isdst=-1;
      const std::time_t at=in.fail()?(std::time_t)-1:std::mktime(&tm);
      if (at==(std::time_t)-1) return reply(400,"Bad Request",{{"error","bad time"}});
      x.at=(int64_t)at*1000;
      if (x.at<now-60000) return reply(400,"Bad Request",{{"error","past"}});
      if (x.at>now+366ll*24*3600*1000) return reply(400,"Bad Request",{{"error","bad time"}});
    }
    std::vector<std::string> ids; const bool all=j.contains("all")&&j["all"]==true;
    if (j.contains("ids")&&j["ids"].is_array()&&j["ids"].size()<=1000) {
      std::vector<std::string> every; std::string w; pick("all","",every,w,true);
      for (auto&e:every) if (std::find(j["ids"].begin(),j["ids"].end(),json(e))!=j["ids"].end()) {ids.push_back(e); if (ids.size()<=20) x.to+=(x.to.empty()?"":", ")+e;}
      if (ids.size()>20) x.to+=" and "+std::to_string(ids.size()-20)+" more";
    } else if (!pick(all?"all":"group",str("group"),ids,x.to)) return reply(404,"Not Found",{{"error","unknown group"}});
    if (ids.empty()) return reply(404,"Not Found",{{"error","unknown id"}});
    for (auto&e:ids) x.pcs[e];
    const std::string why=sw_.add(x); if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    auth_->audit(by,std::string("software to ")+(x.op=="remove"?"remove":"install")+": "+x.it.name+" on "+x.to+(x.at>now?" at "+local_text(x.at,"%Y-%m-%d %H:%M"):""));
    return reply(200,"OK",{{"ok",true},{"id",x.id},{"n",ids.size()}});
  }
  if (post&&u=="/software/cancel") {
    software::job x; if (!sw_.cancel(str("id"),x)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"software cancelled: "+x.it.name+" on "+x.to);
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/maint") {
    // under maintenance or not: "id" or "ids"
    if (!j.contains("on")||!j["on"].is_boolean()) return reply(400,"Bad Request",{{"error","needs \"on\""}});
    const bool on=j["on"].get<bool>(); std::string why,text=clean_message(str("text"),why,200);
    if (on&&why.rfind("too long",0)==0) return reply(400,"Bad Request",{{"error","too long"}});
    std::vector<std::string> ids; std::string list;
    if (!str("id").empty()) ids.push_back(str("id"));
    if (j.contains("ids")&&j["ids"].is_array()&&j["ids"].size()<=1000) for (auto&x:j["ids"]) if (x.is_string()) ids.push_back(x.get<std::string>());
    {
      std::lock_guard<std::mutex> lock(mu_);
      ids.erase(std::remove_if(ids.begin(),ids.end(),[&](const std::string&x){return !mah_.count(x)||removed_.count(x);}),ids.end());
      for (auto&x:ids) {if (on) maint_[x]={text,who.name,now}; else maint_.erase(x);}
    }
    if (ids.empty()) return reply(404,"Not Found",{{"error","unknown id"}});
    save_meta();
    for (size_t i=0;i<ids.size()&&i<20;i++) list+=(i?", ":"")+ids[i];
    if (ids.size()>20) list+=" and "+std::to_string(ids.size()-20)+" more";
    std::replace(text.begin(),text.end(),'\n',' ');
    auth_->audit(by,std::string("maintenance ")+(on?"on":"off")+" for "+list+(on&&!text.empty()?": "+text:""));
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/bookmark") {
    bookmark b; std::string why;
    b.id=str("id"); b.name=clean_message(str("name"),why,60); std::replace(b.name.begin(),b.name.end(),'\n',' ');
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"no name":"too long"}});
    b.kind=str("kind"); b.what=str("what"); b.teach=j.contains("teach")&&j["teach"]==true;
    while (!b.what.empty()&&(b.what.back()==' '||b.what.back()=='\n'||b.what.back()=='\r')) b.what.pop_back();
    if (b.kind!="app"&&b.kind!="site"&&b.kind!="cmd") return reply(400,"Bad Request",{{"error","bad kind"}});
    if (b.what.empty()) return reply(400,"Bad Request",{{"error","empty"}});
    if (b.what.size()>1000) return reply(400,"Bad Request",{{"error","too long"}});
    for (unsigned char c:b.what) if (c<32) return reply(400,"Bad Request",{{"error","one line"}});
    if (b.kind=="site"&&b.what.rfind("https://",0)!=0&&b.what.rfind("http://",0)!=0) return reply(400,"Bad Request",{{"error","bad site"}});
    {
      std::lock_guard<std::mutex> lock(mu_);
      if (b.id.empty()) {
        if (marks_.size()>=100) return reply(400,"Bad Request",{{"error","too many"}});
        int n=0; for (auto&x:marks_) n=std::max(n,std::atoi(x.id.c_str()+1));
        b.id="k"+std::to_string(n+1); marks_.push_back(b);
      } else {
        auto i=std::find_if(marks_.begin(),marks_.end(),[&](const bookmark&x){return x.id==b.id;});
        if (i==marks_.end()) return reply(404,"Not Found",{{"error","unknown"}});
        *i=b;
      }
    }
    save_meta(); auth_->audit(by,"bookmark \""+b.name+"\" saved: "+b.kind+" "+b.what.substr(0,300)+(b.teach?" (teachers too)":""));
    return reply(200,"OK",{{"ok",true},{"id",b.id}});
  }
  if (post&&u=="/bookmark/delete") {
    std::string name;
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto i=std::find_if(marks_.begin(),marks_.end(),[&](const bookmark&x){return x.id==str("id");});
      if (i==marks_.end()) return reply(404,"Not Found",{{"error","unknown"}});
      name=i->name; marks_.erase(i);
      for (auto&x:tpls_) x.marks.erase(std::remove(x.marks.begin(),x.marks.end(),str("id")),x.marks.end());
    }
    save_meta(); auth_->audit(by,"bookmark \""+name+"\" deleted");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/bookmark/run") {
    // on one computer ("pc"), some ("ids"), a group ("group") or all of them ("all")
    bookmark b; std::vector<std::string> ids; std::string to;
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto i=std::find_if(marks_.begin(),marks_.end(),[&](const bookmark&x){return x.id==str("id");});
      if (i==marks_.end()||(!i->teach&&who.role<STAFF)) return reply(404,"Not Found",{{"error","unknown"}});
      b=*i;
    }
    if (j.contains("ids")&&j["ids"].is_array()&&j["ids"].size()<=1000) {
      std::vector<std::string> every; pick("all","",every,to,true); to.clear();
      for (auto&x:every) if (std::find(j["ids"].begin(),j["ids"].end(),json(x))!=j["ids"].end()) {ids.push_back(x); if (ids.size()<=20) to+=(to.empty()?"":", ")+x;}
      if (ids.size()>20) to+=" and "+std::to_string(ids.size()-20)+" more";
    } else {
      const std::string pc=str("pc"),g=str("group"); const bool all=j.contains("all")&&j["all"]==true;
      if (pc.empty()&&g.empty()&&!all) return reply(400,"Bad Request",{{"error","needs \"pc\", \"ids\", \"group\" or \"all\""}});
      if (!pick(!pc.empty()?"pc":all?"all":"group",!pc.empty()?pc:g,ids,to)) return reply(404,"Not Found",{{"error","unknown group"}});
    }
    if (ids.empty()) return reply(404,"Not Found",{{"error","unknown id"}});
    json r=run_bookmark(b,ids,to,by); r["ok"]=true;
    return reply(200,"OK",r);
  }
  if (post&&u=="/template") {
    class_tpl x; std::string why;
    x.id=str("id"); x.name=clean_message(str("name"),why,60); std::replace(x.name.begin(),x.name.end(),'\n',' ');
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"no name":"too long"}});
    x.kind=str("kind"); x.target=x.kind=="all"?"":str("target"); x.focus=str("focus"); x.chat=j.contains("chat")&&j["chat"]==true;
    if (!str("text").empty()) {x.text=clean_message(str("text"),why); if (why.rfind("too long",0)==0) return reply(400,"Bad Request",{{"error","too long"}});}
    std::vector<std::string> ids; std::string to;
    if ((x.kind!="all"&&x.kind!="group")||!pick(x.kind,x.target,ids,to)) return reply(404,"Not Found",{{"error","unknown group"}});
    std::set<std::string> known; for (auto&b:blocklists()) known.insert(b.id);
    {
      std::lock_guard<std::mutex> lock(mu_);
      for (auto&b:marks_) known.insert(b.id);
      if (!x.focus.empty()&&std::none_of(focus_.begin(),focus_.end(),[&](const focus_list&f){return f.id==x.focus;})) x.focus.clear();
      for (auto&[k,v]:{std::pair<const char*,std::vector<std::string>*>{"lists",&x.lists},{"marks",&x.marks}})
        if (j.contains(k)&&j[k].is_array()&&j[k].size()<=200) for (auto&i:j[k]) if (i.is_string()&&known.count(i.get<std::string>())) v->push_back(i.get<std::string>());
      if (x.id.empty()) {
        if (tpls_.size()>=100) return reply(400,"Bad Request",{{"error","too many"}});
        int n=0; for (auto&i:tpls_) n=std::max(n,std::atoi(i.id.c_str()+1));
        x.id="t"+std::to_string(n+1); tpls_.push_back(x);
      } else {
        auto i=std::find_if(tpls_.begin(),tpls_.end(),[&](const class_tpl&y){return y.id==x.id;});
        if (i==tpls_.end()) return reply(404,"Not Found",{{"error","unknown"}});
        *i=x;
      }
    }
    save_meta(); auth_->audit(by,"class template \""+x.name+"\" saved for "+to);
    return reply(200,"OK",{{"ok",true},{"id",x.id}});
  }
  if (post&&u=="/template/delete") {
    std::string name;
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto i=std::find_if(tpls_.begin(),tpls_.end(),[&](const class_tpl&x){return x.id==str("id");});
      if (i==tpls_.end()) return reply(404,"Not Found",{{"error","unknown"}});
      name=i->name; tpls_.erase(i);
    }
    save_meta(); auth_->audit(by,"class template \""+name+"\" deleted");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/look") {
    // programs, network or inventory of one computer, measured now
    const std::string id=str("id"),what=str("what");
    if (what!="procs"&&what!="net"&&what!="inv") return reply(400,"Bad Request",{{"error","needs \"id\" and \"what\""}});
    const fs_ans a=fs_ask(id,false,{{"type","look"},{"what",what}},40000);
    if (a.st!=404) auth_->audit(by,std::string(what=="procs"?"processes":what=="net"?"network":"inventory")+" of "+id+" looked at"+(a.st==200?"":" (failed)"));
    if (a.st!=200) return reply(a.st,"Error",{{"error","failed"},{"why",a.why}});
    if (what=="inv") return reply(200,"OK",{{"ok",true},{"data",inv_.one(id)}});
    const json d=json::parse(a.data,nullptr,false);
    return reply(200,"OK",{{"ok",true},{"data",d}});
  }
  if (!post&&u=="/inventory") {
    std::set<std::string> ids; {std::lock_guard<std::mutex> lock(mu_); for (auto&[x,m]:mah_) if (!removed_.count(x)) ids.insert(x);}
    return reply(200,"OK",{{"ok",true},{"pcs",inv_.all(ids)}});
  }
  if (post&&u=="/inventory/get") {
    const json x=inv_.one(str("id"));
    if (x.is_null()) return reply(404,"Not Found",{{"error","unknown"}});
    return reply(200,"OK",{{"ok",true},{"data",x}});
  }
  if (post&&u=="/inventory/find") {
    std::vector<std::string> ids; std::string to;
    if (str("q").empty()||str("q").size()>200) return reply(400,"Bad Request",{{"error","needs \"q\""}});
    if (!pick(str("kind")=="group"?"group":"all",str("target"),ids,to,true)) return reply(404,"Not Found",{{"error","unknown group"}});
    json r=inv_.find(str("q"),ids); r["ok"]=true;
    return reply(200,"OK",r);
  }
  if (!post&&u=="/lessons") {
    json a=json::array();
    for (auto&l:lessons_.list()) a.push_back(lessons::say(l,false));
    return reply(200,"OK",{{"ok",true},{"lessons",a}});
  }
  if (post&&u=="/lesson/start") {
    lesson l; std::string why; std::vector<std::string> ids;
    l.name=clean_message(str("name"),why,60); std::replace(l.name.begin(),l.name.end(),'\n',' ');
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"no name":"too long"}});
    l.kind=str("kind"); l.target=l.kind=="all"?"":str("target");
    if ((l.kind!="all"&&l.kind!="group")||!pick(l.kind,l.target,ids,l.to)) return reply(404,"Not Found",{{"error","unknown group"}});
    class_tpl tp;
    if (!str("template").empty()) {
      std::lock_guard<std::mutex> lock(mu_);
      auto i=std::find_if(tpls_.begin(),tpls_.end(),[&](const class_tpl&x){return x.id==str("template");});
      if (i==tpls_.end()) return reply(404,"Not Found",{{"error","unknown template"}});
      tp=*i; tp.kind=l.kind; tp.target=l.target;
    }
    l.id=rand_hex(8); l.by=who.name; l.start=now;
    for (auto&id:ids) l.pcs[id];
    if (!lessons_.start(l).empty()) return reply(409,"Conflict",{{"error","open"}});
    auth_->audit(by,"class session \""+l.name+"\" started for "+l.to+(tp.id.empty()?"":", template \""+tp.name+"\""));
    if (!tp.id.empty()) tpl_start(tp,by,who.role);
    return reply(200,"OK",{{"ok",true},{"lesson",lessons::say(l,false)}});
  }
  if (post&&u=="/lesson/pause") {
    if (!j.contains("on")||!j["on"].is_boolean()) return reply(400,"Bad Request",{{"error","needs \"on\""}});
    lesson l;
    if (!lessons_.running(l)||!lessons_.pause(j["on"]).empty()) return reply(409,"Conflict",{{"error","none"}});
    if (l.paused!=j["on"].get<bool>()) auth_->audit(by,"class session \""+l.name+"\" "+(l.paused?"resumed":"paused"));
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/lesson/end") {
    lesson l;
    if (!lessons_.running(l)) return reply(409,"Conflict",{{"error","none"}});
    lesson_end(by);
    lessons_.get(l.id,l);
    return reply(200,"OK",{{"ok",true},{"lesson",lessons::say(l,true)}});
  }
  if (post&&u=="/lesson/get") {
    lesson l;
    if (!lessons_.get(str("id"),l)) return reply(404,"Not Found",{{"error","unknown"}});
    return reply(200,"OK",{{"ok",true},{"lesson",lessons::say(l,true)}});
  }
  if (post&&u=="/lesson/delete") {
    std::string name;
    if (!lessons_.drop(str("id"),name)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"report of the class session \""+name+"\" deleted");
    return reply(200,"OK",{{"ok",true}});
  }
  if (!post&&u=="/polls") {
    json a=json::array();
    for (auto&p:polls_.list()) a.push_back(poll_json(p));
    return reply(200,"OK",{{"ok",true},{"polls",a}});
  }
  if (post&&u=="/poll") {
    // for one computer ("id"), a group ("group") or all of them ("all")
    const std::string id=str("id"),gid=str("group");
    const bool all=j.contains("all")&&j["all"]==true;
    if (id.empty()&&gid.empty()&&!all) return reply(400,"Bad Request",{{"error","needs \"q\", \"opts\", and \"id\", \"group\" or \"all\""}});
    question p; std::string why; std::vector<std::string> ids;
    p.kind=!id.empty()?"pc":all?"all":"group"; p.target=!id.empty()?id:all?"":gid;
    if (!pick(p.kind,p.target,ids,p.to)) return reply(404,"Not Found",{{"error","unknown group"}});
    if (!id.empty()) {std::lock_guard<std::mutex> lock(mu_); if (!mah_.count(id)||removed_.count(id)) return reply(404,"Not Found",{{"error","unknown id"}});}
    p.q=clean_message(str("q"),why,300);
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"no question":"too long"}});
    if (j.contains("opts")&&j["opts"].is_array()) for (auto&x:j["opts"]) {
      std::string o=clean_message(x.is_string()?x.get<std::string>():"",why,100);
      std::replace(o.begin(),o.end(),'\n',' ');
      if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"answers":"too long"}});
      if (std::find(p.opts.begin(),p.opts.end(),o)!=p.opts.end()) return reply(400,"Bad Request",{{"error","same"}});
      p.opts.push_back(o);
      if (p.opts.size()>polls::MOST) break;
    }
    if (p.opts.size()<polls::MIN||p.opts.size()>polls::MOST) return reply(400,"Bad Request",{{"error","answers"}});
    p.id=rand_hex(8); p.by=who.name; p.at=now; p.show=j.contains("show")&&j["show"]==true;
    if (!polls_.start(p).empty()) return reply(409,"Conflict",{{"error","open"}});
    auth_->audit(by,"poll for "+p.to+": "+p.q);
    push_desk("");
    return reply(200,"OK",{{"ok",true},{"id",p.id}});
  }
  if (post&&(u=="/poll/end"||u=="/poll/delete")) {
    question p;
    if (!(u=="/poll/end"?polls_.end(str("id"),now,p):polls_.drop(str("id"),p))) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"poll "+std::string(u=="/poll/end"?"ended":"deleted")+", "+std::to_string(p.votes.size())+(p.votes.size()==1?" answer: ":" answers: ")+p.q);
    if (lesson l;u=="/poll/end"&&lessons_.running(l)&&p.at>=l.start) lessons_.poll(now,p.q,p.opts,p.sums());
    push_desk("");
    return reply(200,"OK",{{"ok",true}});
  }
  if (!post&&u=="/comply") return reply(200,"OK",{{"ok",true},{"rules",comply_json()}});
  if (post&&u=="/comply/rule") {
    std::string no; comply::rule r{str("id"),clean_message(str("name"),no,120),str("match"),str("min"),str("os"),str("group")};
    if (!no.empty()) return reply(400,"Bad Request",{{"error","no name"}});
    if (!r.group.empty()) {std::vector<std::string> x; std::string to; if (!pick("group",r.group,x,to,true)) return reply(404,"Not Found",{{"error","unknown group"}});}
    if (const std::string why=comply_.set(r);!why.empty()) return reply(why=="unknown"?404:400,"Error",{{"error",why}});
    auth_->audit(by,"required program saved: "+r.name+(r.min.empty()?"":r.min=="latest"?", the newest version":", from version "+r.min));
    return reply(200,"OK",{{"ok",true},{"id",r.id},{"rules",comply_json()}});
  }
  if (post&&u=="/comply/delete") {
    std::string name; if (!comply_.drop(str("id"),name)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"required program deleted: "+name);
    return reply(200,"OK",{{"ok",true},{"rules",comply_json()}});
  }
  if (post&&u=="/comply/ask") {              // new inventories of all that are on, a few in a second
    std::lock_guard<std::mutex> lock(mu_); inv_now_.clear();
    for (auto&[k,c]:conns_) if (c.authed&&c.look&&!c.helper&&!removed_.count(c.id)) inv_now_.insert(c.id);
    return reply(200,"OK",{{"ok",true},{"n",inv_now_.size()}});
  }
  if (!post&&u=="/wear") {
    std::vector<std::string> ids; std::string to; pick("all","",ids,to,true);
    std::map<std::string,std::pair<std::vector<int64_t>,std::vector<int64_t>>> bad;
    {std::lock_guard<std::mutex> lock(mu_); for (auto&[id,b]:bad_) bad[id]={{b.sys.begin(),b.sys.end()},{b.app.begin(),b.app.end()}};}
    json r=wear_.find(ids,bad,now); r["ok"]=true;
    return reply(200,"OK",r);
  }
  if (!post&&u=="/monitors") {json o=mon_.list(now); o["ok"]=true; o["edit"]=who.role>=ADMIN; return reply(200,"OK",o);}
  if (!post&&u.rfind("/monitor?id=",0)==0) {
    json o=mon_.one(u.substr(12),now); if (o.is_null()) return reply(404,"Not Found",{{"error","unknown"}});
    o["ok"]=true; return reply(200,"OK",o);
  }
  if (post&&u=="/monitor") {
    monitor::def d; std::string why,id;
    auto line=[&](const char*k,size_t most){std::string x=str(k); if (!x.empty()) x=clean_message(x,why,most); if (x.find('\n')!=std::string::npos) why="one line only"; return x;};
    d.id=str("mid"); d.name=line("name",60); d.kind=str("kind"); d.target=str("target"); d.group=line("group",40); d.want=line("want",200); d.server=str("server");
    auto num=[&](const char*k,int def){return j.contains(k)&&j[k].is_number_integer()?j[k].get<int>():def;};
    d.port=num("port",0); d.every=num("every",300); d.own=j.contains("own")&&j["own"]==true; d.on=!j.contains("on")||j["on"]!=false;
    const bool fresh=d.id.empty();
    if (why.empty()) why=mon_.set(d,id);
    if (!why.empty()) return reply(why=="unknown"?404:why=="full"?409:400,"Error",{{"error",why}});
    auth_->audit(by,std::string("service \"")+d.name+"\" "+(fresh?"added":"changed")+": "+d.kind+" "+d.target.substr(0,200)+(d.port?":"+std::to_string(d.port):""));
    return reply(200,"OK",{{"ok",true},{"mid",id}});
  }
  if (post&&u=="/monitor/delete") {
    std::string name; if (!mon_.drop(str("mid"),name)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"service \""+name+"\" removed"); return reply(200,"OK",{{"ok",true}});
  }
  if (!post&&u.compare(0,9,"/ai?days=")==0) {
    const std::string d=u.substr(9); if (d!="1"&&d!="7"&&d!="30"&&d!="90") return reply(400,"Bad Request",{{"error","bad range"}});
    json o=ai_.list(std::stoi(d),now); o["ok"]=true; {std::lock_guard<std::mutex> lock(mu_); int k=0; for (auto&[x,c]:conns_) k+=c.authed&&c.ai&&!c.helper; o["on"]=k;} return reply(200,"OK",o);
  }
  if (post&&u=="/ai/ask") {std::lock_guard<std::mutex> lock(mu_); int k=0; ai_ask_.clear(); for (auto&[x,c]:conns_) k+=c.authed&&c.ai&&!c.helper; return reply(200,"OK",{{"ok",true},{"n",k}});}
  if (!post&&u=="/channels") {json o=note_.list(); o["ok"]=true; return reply(200,"OK",o);}
  if (post&&u=="/channels") {
    notifier::chan c; std::string why,id; c.id=str("cid"); c.kind=str("kind"); c.lang=str("lang"); c.name=str("name").empty()?"":clean_message(str("name"),why,60); std::replace(c.name.begin(),c.name.end(),'\n',' ');
    auto num=[&](const char*k,int d){return j.contains(k)&&j[k].is_number_integer()?j[k].get<int>():d;}; auto yes=[&](const char*k){return !j.contains(k)||j[k]!=false;};
    c.on=yes("on"); c.over=yes("over"); c.wake=yes("wake"); c.least=num("least",2); c.remind=num("remind",0); c.from=num("from",-1); c.to=num("to",-1);
    if (j.contains("set")&&j["set"].is_object()) for (auto&[k,x]:j["set"].items()) if (x.is_string()) c.set[k]=x.get<std::string>();
    const bool fresh=c.id.empty(); why=why.empty()?note_.set(c,!fresh,id):"name";
    if (!why.empty()) return reply(why=="unknown"?404:why=="full"?409:why=="cannot save"?500:400,"Error",{{"error",why}});
    auth_->audit(by,"notification channel \""+c.name+"\" ("+c.kind+") "+(fresh?"added":"changed")); return reply(200,"OK",{{"ok",true},{"cid",id}});
  }
  if (post&&u=="/channels/delete") {
    std::string name; if (!note_.drop(str("cid"),name)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"notification channel \""+name+"\" removed"); return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/channels/level") {
    const int l=j.contains("level")&&j["level"].is_number_integer()?j["level"].get<int>():-1;
    if (!note_.level(str("kind"),l)) return reply(400,"Bad Request",{{"error","bad value"}});
    auth_->audit(by,"severity of "+str("kind")+": "+(l==3?"critical":l==2?"warning":l?"information":"no notifications")); return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/channels/test") {
    notifier::sent r; if (!note_.test(str("cid"),r,now)) return reply(404,"Not Found",{{"error","unknown"}});
    return reply(200,"OK",{{"ok",true},{"sent",r.ok},{"why",r.why},{"fp",r.fp}});
  }
  if (post&&u=="/monitor/now") return mon_.now(str("mid"))?reply(200,"OK",{{"ok",true}}):reply(404,"Not Found",{{"error","unknown"}});
  if (!post&&u=="/network") {
    std::vector<topo::pc_of> v; for (auto&m:machines()) v.push_back({m.id,std::string(status_of(m,now))!="offline"});
    json r=topo_.map(v,now); r["ok"]=true;
    // the last addresses of computers that are off (to wake one, for example) are for administrators only
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&g:r["segs"]) for (auto&p:g["pcs"]) if (p["on"]==false) {
      if (who.role<ADMIN) {p.erase("ip"); p.erase("mac");}
      else if (p["mac"]=="") if (auto m=macs_.find(p["id"].get<std::string>());m!=macs_.end()&&!m->second.empty()) p["mac"]=m->second[0];
    } else p.erase("mac");
    return reply(200,"OK",r);
  }
  if (post&&u=="/network/ask") {
    std::lock_guard<std::mutex> lock(mu_); int k=0; topo_ask_.clear(); for (auto&[x,c]:conns_) k+=c.authed&&c.topo&&!c.helper;
    return reply(200,"OK",{{"ok",true},{"n",k}});
  }
  if (post&&u=="/network/name") {
    std::string why,s=str("name"); if (!s.empty()) {s=clean_message(s,why,60); std::replace(s.begin(),s.end(),'\n',' '); if (!why.empty()&&why!="empty message") return reply(400,"Bad Request",{{"error","too long"}});}
    if (!topo_.name(str("mac"),s)) return reply(400,"Bad Request",{{"error","unknown address"}});
    auth_->audit(by,"network device "+topo::mac_of(str("mac"))+(s.empty()?" has no name now":" named \""+s+"\"")); return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/sound") {
    // of one computer: what there is. with "vol", "mute" or "out": sets it, also for "ids", "group" or "all"
    std::vector<std::string> ids; std::string to; json x=json::object();
    if (int st=pick_some(j,ids,to)) return reply(st,"Error",{{"error","unknown"}});
    if (j.contains("vol")) {if (!j["vol"].is_number_integer()||j["vol"]<0||j["vol"]>100) return reply(400,"Bad Request",{{"error","\"vol\" is 0 to 100"}}); x["vol"]=j["vol"];}
    if (j.contains("mute")) {if (!j["mute"].is_boolean()) return reply(400,"Bad Request",{{"error","bad \"mute\""}}); x["mute"]=j["mute"];}
    if (!str("out").empty()) {if (ids.size()!=1||str("out").size()>500) return reply(400,"Bad Request",{{"error","\"out\" is for one computer"}}); x["out"]=str("out");}
    if (x.empty()&&ids.size()!=1) return reply(400,"Bad Request",{{"error","needs \"vol\" or \"mute\""}});
    const auto v=control(ids,x.empty()?"sound":"sound_set",x.empty()?"":x.dump());
    json res=json::array(); int ok=0; for (auto&r:v) {ok+=r.st==200; res.push_back({{"id",r.id},{"st",r.st},{"why",r.why}});}
    if (!x.empty()) auth_->audit(by,"sound of "+to+": "+(x.contains("vol")?"volume "+std::to_string(x["vol"].get<int>())+"% ":"")+(x.contains("mute")?x["mute"]==true?"muted ":"not muted ":"")+(x.contains("out")?"another output ":"")+"("+std::to_string(ok)+" of "+std::to_string(v.size())+")");
    json got=v.size()==1?json::parse(v[0].data,nullptr,false):json();
    return reply(200,"OK",{{"ok",true},{"results",res},{"sound",got.is_array()&&got.size()==1?got[0]:json()}});
  }
  if (post&&u=="/devices") {
    // "mic", "cam", "usb": true allowed, false turned off, until somebody turns it on again
    std::vector<std::string> ids; std::string to,what;
    if (j.contains("usb")&&who.role<STAFF) return reply(403,"Forbidden",{{"error","role"}});
    for (const char*k:{"mic","cam","usb"}) if (j.contains(k)) {if (!j[k].is_boolean()) return reply(400,"Bad Request",{{"error","bad value"}}); what+=(what.empty()?"":", ")+std::string(k[0]=='m'?"microphone ":k[0]=='c'?"camera ":"USB storage ")+(j[k]==true?"on":"off");}
    if (what.empty()) return reply(400,"Bad Request",{{"error","needs \"mic\", \"cam\" or \"usb\""}});
    if (int st=pick_some(j,ids,to)) return reply(st,"Error",{{"error","unknown"}});
    {
      std::lock_guard<std::mutex> lock(mu_);
      for (auto&i:ids) {
        dev_t&x=dev_[i]; if (j.contains("mic")) x.mic=j["mic"]; if (j.contains("cam")) x.cam=j["cam"]; if (j.contains("usb")) x.usb=j["usb"];
        x.a=json(); x.h=json();
      }
    }
    for (auto&i:ids) dev_push(i);
    {std::lock_guard<std::mutex> lock(mu_); for (auto&i:ids) if (auto d=dev_.find(i);d!=dev_.end()&&d->second.mic&&d->second.cam&&d->second.usb&&!d->second.a_did&&!d->second.h_did) dev_.erase(d);}
    save_meta(); auth_->audit(by,what+" on "+to);
    return reply(200,"OK",{{"ok",true},{"n",ids.size()}});
  }
  if (!post&&u=="/people") {
    // who can take care of something. only the names
    json a=json::array();
    for (const auto&x:auth_->accounts()) if (x.on) a.push_back({{"name",x.name},{"role",role_name(x.role)}});
    return reply(200,"OK",{{"people",a}});
  }
  if (!post&&(u=="/help"||u=="/incidents")) {
    json a=json::array();
    for (auto&i:(u=="/help"?help_:inc_).list(true)) {a.push_back(case_json(i,false)); if (a.size()>=200) break;}
    return reply(200,"OK",{{"ok",true},{"closed",a}});
  }
  if (post&&u=="/incident") {
    cases::item i; std::string why,to;
    i.title=clean_message(str("title"),why,120); std::replace(i.title.begin(),i.title.end(),'\n',' ');
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"no title":"too long"}});
    if (!str("text").empty()) {i.text=clean_message(str("text"),why,1000); if (why.rfind("too long",0)==0) return reply(400,"Bad Request",{{"error","too long"}});}
    if (j.contains("ids")&&!j["ids"].empty()&&pick_some(json{{"ids",j["ids"]}},i.pcs,to)) return reply(404,"Not Found",{{"error","unknown id"}});
    i.kind="own"; i.by=who.name;
    if (!inc_.add(i,now).empty()) return reply(409,"Conflict",{{"error","full"}});
    tell(i); auth_->audit(by,"incident \""+i.title+"\" created");
    return reply(200,"OK",{{"ok",true},{"item",case_json(i,true)}});
  }
  if (post&&(u=="/help/get"||u=="/help/set"||u=="/incident/get"||u=="/incident/set")) {
    const bool help=u[1]=='h'; cases&c=help?help_:inc_; cases::item i;
    if (!c.get(str("id"),i)) return reply(404,"Not Found",{{"error","unknown"}});
    if (u.compare(u.size()-3,3,"get")==0) return reply(200,"OK",{{"ok",true},{"item",case_json(i,true)}});
    std::string note,no; const std::string st=str("st"),own=auth::clean_name(str("owner"));
    if (!str("note").empty()) {note=clean_message(str("note"),no,1000); if (no.rfind("too long",0)==0) return reply(400,"Bad Request",{{"error","too long"}});}
    const bool has=j.contains("owner")&&j["owner"].is_string();
    if (has&&!own.empty()) {const auto v=auth_->accounts(); if (std::none_of(v.begin(),v.end(),[&](const auto&x){return x.on&&x.name==own&&(help||x.role>=STAFF);})&&own!=who.name) return reply(404,"Not Found",{{"error","unknown person"}});}
    if (help&&!i.open()) return reply(409,"Conflict",{{"error","changed"},{"item",case_json(i,true)}});      // the student raises the hand again
    const std::string r=c.set(i.id,who.name,j.contains("upd")&&j["upd"].is_number_integer()?j["upd"].get<int64_t>():0,st.empty()?nullptr:&st,has?&own:nullptr,note.empty()?nullptr:&note,now,i);
    if (r=="changed") return reply(409,"Conflict",{{"error",r},{"item",case_json(i,true)}});
    if (!r.empty()) return reply(r=="unknown"?404:400,"Error",{{"error",r}});
    const std::string what=help?"help for "+i.key:"incident \""+(i.kind=="own"?i.title:i.kind+(i.kind=="service_down"?" ":" in group ")+i.title)+"\"";
    if (!st.empty()||has) auth_->audit(by,what+": "+(st.empty()?"":i.st)+(has?std::string(st.empty()?"":", ")+(own.empty()?"nobody":own):""));
    if (!help) {const std::string k=i.key.empty()?"own|"+i.id:i.key; if (!i.open()) note_.clear(k,now); else if (i.st!="open") note_.taken(k);}
    if (help) {if (!i.open()) chat_.hand(i.key,false,now); push_desk("");}
    return reply(200,"OK",{{"ok",true},{"item",case_json(i,true)}});
  }
  if (post&&u=="/shot") {
    std::vector<std::string> ids; std::string to;
    if (int st=pick_some(j,ids,to)) return reply(st,"Error",{{"error",st==400?"needs \"id\", \"ids\", \"group\" or \"all\"":"unknown"}});
    const bool tell=!(j.contains("tell")&&j["tell"]==false); const std::string id=rand_hex(8);
    if (!shots_.start(id,who.name,tell,ids,now)) return reply(429,"Too Many Requests",{{"error","busy"}});
    auth_->audit(by,"screenshot of "+to+(tell?"":", without telling the students"));
    shot_ask();
    return reply(200,"OK",{{"ok",true},{"id",id},{"n",ids.size()}});
  }
  if (post&&u=="/shot/get") {
    shots::job x; std::vector<std::string> got; json p=json::object();
    if (j.contains("got")&&j["got"].is_array()) for (auto&k:j["got"]) if (k.is_string()) got.push_back(k.get<std::string>());
    if (!shots_.get(str("id"),who.name,got,now,x)) return reply(404,"Not Found",{{"error","unknown"}});
    if (!got.empty()) shot_ask();
    for (auto&[pc,y]:x.pcs) p[pc]={{"st",y.st},{"why",y.why},{"at",y.at}};
    return reply(200,"OK",{{"ok",true},{"pcs",p}});
  }
  if (post&&u=="/shot/pic") {
    std::string jpg;
    if (!shots_.read(str("id"),who.name,str("pc"),jpg)) return reply(404,"Not Found",{{"error","unknown"}});
    head["Content-Type"]="image/jpeg";
    return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,jpg);
  }
  if (post&&u=="/shot/end") {shots_.end(str("id"),who.name); return reply(200,"OK",{{"ok",true}});}
  if (!post&&u=="/works") {
    json a=json::array();
    for (auto&w:works_.list()) a.push_back(work_json(w,false));
    return reply(200,"OK",{{"ok",true},{"works",a}});
  }
  if (post&&u=="/work") {
    // for one computer ("id"), a group ("group") or all of them ("all"). "date" and "time": the deadline
    works::work w; std::string why; std::vector<std::string> ids;
    const std::string id=str("id"),gid=str("group");
    const bool all=j.contains("all")&&j["all"]==true;
    if (id.empty()&&gid.empty()&&!all) return reply(400,"Bad Request",{{"error","needs \"title\", and \"id\", \"group\" or \"all\""}});
    w.kind=!id.empty()?"pc":all?"all":"group"; w.target=!id.empty()?id:all?"":gid;
    if (!pick(w.kind,w.target,ids,w.to)) return reply(404,"Not Found",{{"error","unknown group"}});
    if (!id.empty()) {std::lock_guard<std::mutex> lock(mu_); if (!mah_.count(id)||removed_.count(id)) return reply(404,"Not Found",{{"error","unknown id"}});}
    w.title=clean_message(str("title"),why,100); std::replace(w.title.begin(),w.title.end(),'\n',' ');
    if (!why.empty()) return reply(400,"Bad Request",{{"error",why=="empty message"?"no title":"too long"}});
    if (!str("text").empty()) {w.text=clean_message(str("text"),why,1000); if (why.rfind("too long",0)==0) return reply(400,"Bad Request",{{"error","too long"}});}
    if (!str("date").empty()) {
      std::tm tm{}; std::istringstream in(str("date")+" "+str("time")); in>>std::get_time(&tm,"%Y-%m-%d %H:%M"); tm.tm_isdst=-1;
      const std::time_t t=in.fail()?(std::time_t)-1:std::mktime(&tm);
      if (t==(std::time_t)-1||(w.due=(int64_t)t*1000)<=now) return reply(400,"Bad Request",{{"error","bad time"}});
      w.hard=j.contains("hard")&&j["hard"]==true;
    }
    if (lesson l;j.contains("lesson")&&j["lesson"]==true) {if (!lessons_.running(l)) return reply(409,"Conflict",{{"error","no session"}}); w.lesson=l.id;}
    w.id=rand_hex(8); w.by=who.name; w.at=now;
    if (!works_.add(w)) return reply(409,"Conflict",{{"error","full"}});
    auth_->audit(by,"assignment for "+w.to+": \""+w.title+"\"");
    push_desk("");
    return reply(200,"OK",{{"ok",true},{"work",work_json(w,true)}});
  }
  if (post&&u.rfind("/work/",0)==0) {
    works::work w;
    if (!works_.get(str("id"),w)) return reply(404,"Not Found",{{"error","unknown"}});
    if (u=="/work/get") return reply(200,"OK",{{"ok",true},{"work",work_json(w,true)}});
    if (u=="/work/close") {
      if (!j.contains("on")||!j["on"].is_boolean()) return reply(400,"Bad Request",{{"error","needs \"on\""}});
      const bool on=j["on"].get<bool>();
      if (!works_.close(w.id,on,now,w)) return reply(404,"Not Found",{{"error","unknown"}});
      auth_->audit(by,"assignment \""+w.title+"\" "+(on?"closed":"opened again"));
      push_desk("");
      return reply(200,"OK",{{"ok",true},{"work",work_json(w,true)}});
    }
    if (u=="/work/delete") {
      if (!works_.drop(w.id,w)) return reply(404,"Not Found",{{"error","unknown"}});
      auth_->audit(by,"assignment \""+w.title+"\" deleted with "+std::to_string(w.files.size())+(w.files.size()==1?" file":" files"));
      push_desk("");
      return reply(200,"OK",{{"ok",true}});
    }
    if (u=="/work/remind") {
      if (!w.open(now)) return reply(409,"Conflict",{{"error","closed"}});
      const auto ids=work_missing(w); int sent=0;
      for (auto&r:control(ids,"message","กรุณาส่งงาน: "+w.title+"\nPlease submit your assignment: "+w.title)) sent+=r.st==200;
      auth_->audit(by,"reminder of assignment \""+w.title+"\" to "+std::to_string(sent)+" of "+std::to_string(ids.size())+" computers without a file");
      return reply(200,"OK",{{"ok",true},{"sent",sent},{"of",ids.size()}});
    }
    if (u=="/work/file") {
      if (!j.contains("at")||!j["at"].is_number_unsigned()) return reply(400,"Bad Request",{{"error","needs \"at\""}});
      std::string d; works::file x; const uint64_t at=j["at"].get<uint64_t>();
      if (!works_.read(w.id,str("f"),at,4*1024*1024,d,x,w)) return reply(404,"Not Found",{{"error","unknown"}});
      bool say=false;                        // once for all files of an assignment, not once for each
      {std::lock_guard<std::mutex> lock(mu_); int64_t&last=work_log_[who.name+" "+w.id]; if (!last||now-last>600000) {last=now; say=true;}}
      if (say) auth_->audit(by,"files of assignment \""+w.title+"\" downloaded");
      head["Content-Type"]="application/octet-stream"; head["X-Size"]=std::to_string(x.size);
      return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,d);
    }
  }
  if (post&&u=="/chat/on") {
    if (!j.contains("on")||!j["on"].is_boolean()) return reply(400,"Bad Request",{{"error","needs \"on\""}});
    const bool on=j["on"].get<bool>();
    set_chat(on);
    auth_->audit(by,std::string("messages from students ")+(on?"on":"off"));
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/chat/hand"&&j.contains("all")&&j["all"]==true) {help_end("",who.name,"done"); push_desk(""); return reply(200,"OK",{{"ok",true}});}
  if (post&&u.rfind("/chat/",0)==0) {
    const std::string id=str("id");
    {std::lock_guard<std::mutex> lock(mu_); if (!mah_.count(id)||removed_.count(id)) return reply(id.empty()?400:404,"Error",{{"error",id.empty()?"needs \"id\"":"unknown id"}});}
    if (u=="/chat/get") {
      // "seen": the newest one that a teacher has on the screen
      if (j.contains("seen")&&j["seen"].is_number_unsigned()) chat_.seen(id,j["seen"].get<uint64_t>());
      json l=json::array();
      for (auto&x:chat_.get(id)) l.push_back({{"n",x.n},{"at",x.at},{"who",x.who},{"text",x.text},{"f",x.f},{"name",x.name},{"size",x.size}});
      return reply(200,"OK",{{"ok",true},{"msgs",l}});
    }
    if (u=="/chat/say") {
      std::string why; const std::string text=clean_message(str("text"),why);
      if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
      chat_.add(id,who.name,text,now);
      auth_->audit(by,"answer to "+id+": "+text);
      push_desk(id);
      return reply(200,"OK",{{"ok",true}});
    }
    if (u=="/chat/file") {
      if (!j.contains("at")||!j["at"].is_number_unsigned()) return reply(400,"Bad Request",{{"error","needs \"at\""}});
      std::string d; chat::entry e; const uint64_t at=j["at"].get<uint64_t>();
      if (!chat_.read(id,str("f"),at,4*1024*1024,d,e)) return reply(404,"Not Found",{{"error","unknown"}});
      if (!at) auth_->audit(by,"file \""+e.name+"\" from "+id+" downloaded");
      head["Content-Type"]="application/octet-stream"; head["X-Size"]=std::to_string(e.size);
      return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,d);
    }
    if (u=="/chat/clear") {
      if (chat_.clear(id)) auth_->audit(by,"messages with "+id+" deleted");
      push_desk(id);
      return reply(200,"OK",{{"ok",true}});
    }
    if (u=="/chat/hand") {help_end(id,who.name,"done"); push_desk(""); return reply(200,"OK",{{"ok",true}});}
  }
  if (post&&u=="/wake") {
    // turns computers on that are off: one ("id"), a group ("group") or all of them ("all")
    const std::string id=str("id"),gid=str("group");
    const bool all=j.contains("all")&&j["all"]==true;
    std::string to=id.empty()?all?"all computers":"":id;
    std::set<std::string> in;
    if (id.empty()&&!all) for (auto&g:groups()) if (g.id==gid) {to="group \""+g.name+"\""; in.insert(g.ids.begin(),g.ids.end());}
    if (to.empty()&&gid.empty()&&j.contains("ids")&&j["ids"].is_array()) {
      for (auto&x:j["ids"]) if (x.is_string()&&in.size()<1000) in.insert(x.get<std::string>());
      if (!in.empty()) to="chosen computers";
    }
    if (to.empty()) return reply(gid.empty()?400:404,"Error",{{"error",gid.empty()?"needs \"id\", \"ids\", \"group\" or \"all\"":"unknown group"}});
    if (!id.empty()) in={id};
    std::vector<std::string> ids,macs;
    for (auto&x:asleep()) if (all||in.count(x)) ids.push_back(x);
    {
      std::lock_guard<std::mutex> lock(mu_);
      for (auto&x:ids) for (auto&m:macs_[x]) macs.push_back(m);
    }
    if (ids.empty()) return reply(409,"Conflict",{{"error","nothing to wake"}});
    const int nets=wake_send(macs);
    auth_->audit(by,"wake-up signal to "+to+" ("+std::to_string(ids.size())+(ids.size()==1?" computer":" computers")+(nets?")":", could not be sent)"));
    if (!nets) return reply(502,"Error",{{"error","not sent"}});
    return reply(200,"OK",{{"ok",true},{"ids",ids}});
  }
  if (post&&(u=="/services"||u=="/service")) {
    // the services of one computer, through its helper. administrators only (role_for)
    const std::string id=str("id"),name=str("service"),what=str("what");
    const bool list=u=="/services";
    static const std::set<std::string> CAN={"start","stop","restart","auto","manual","off"};
    if (id.empty()||(!list&&(name.empty()||name.size()>256||!CAN.count(what)))) return reply(400,"Bad Request",{{"error","needs \"id\", \"service\" and \"what\""}});
    fs_ans a=fs_ask(id,true,list?json{{"op","services"}}:json{{"op","service"},{"service",name},{"what",what}},list?20000:60000);
    if (a.why=="unknown action") a={501,"too old",""};
    std::string note,nm=clean_message(name,note); for (char&c:nm) if (c=='\n') c=' ';
    static const std::map<std::string,const char*> SAY={{"start","started"},{"stop","stopped"},{"restart","restarted"},{"auto","set to start by itself"},{"manual","set to start when needed"},{"off","switched off"}};
    if (a.st!=404) auth_->audit(by,(list?"list of services on "+id:"service \""+nm+"\" on "+id+" "+SAY.at(what))+(a.st==200?"":" (did not work: "+(a.why.empty()?"failed":a.why)+")"));
    if (a.st!=200) return reply(a.st,"Error",{{"error","failed"},{"why",a.why}});
    json got=json::parse(a.data,nullptr,false);
    return reply(200,"OK",{{"ok",true},{"list",got.is_object()&&got.contains("list")&&got["list"].is_array()?got["list"]:json::array()}});
  }
  if (post&&u.rfind("/terminals",0)==0) {
    // the terminals of one computer that go on by themselves. administrators only (role_for); to read or
    // name one it has to be one's own, to end it not
    static const std::map<std::string,const char*> OPS={{"/terminals","terms"},{"/terminals/name","term_name"},{"/terminals/end","term_kill"},{"/terminals/output","term_log"}};
    const auto op=OPS.find(u); const std::string id=str("id"),t=str("s");
    if (op==OPS.end()) return reply(404,"Not Found",{{"error","unknown"}});
    if (id.empty()||(u!="/terminals"&&(t.size()!=hp::SID||t.find_first_not_of("0123456789abcdef")!=std::string::npos))) return reply(400,"Bad Request",{{"error","needs \"id\" and \"s\""}});
    json m={{"op",op->second},{"s",t},{"by",who.name}};
    if (u=="/terminals/name") {
      std::string why,nm=str("name"); if (!nm.empty()) nm=clean_message(nm,why,40);
      if (!why.empty()||nm.find('\n')!=std::string::npos) return reply(400,"Bad Request",{{"error",why.empty()?"one line only":why}});
      m["name"]=nm;
    }
    fs_ans a=fs_ask(id,true,m,20000);
    if (a.why=="unknown action") a={501,"too old",""};
    if (a.st==200&&u=="/terminals/end") auth_->audit(by,"terminal "+t.substr(0,6)+" on "+id+" ended");
    if (a.st==200&&u=="/terminals/output") auth_->audit(by,"output of terminal "+t.substr(0,6)+" on "+id+" downloaded");
    if (a.st!=200) return reply(a.st,"Error",{{"error","failed"},{"why",a.why}});
    json got=json::parse(a.data,nullptr,false);
    if (!got.is_object()) return reply(502,"Error",{{"error","failed"}});
    for (auto k:{"type","n","why"}) got.erase(k);
    return reply(200,"OK",got);
  }
  if (post&&u=="/docker/jobs") return reply(200,"OK",{{"ok",true},{"jobs",dock_.say()},{"now",now}});
  if (post&&u=="/docker/jobs/stop") {
    std::string w; if (!dock_.stop(str("job"),w)) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"called off for the computers that still waited: "+w); return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/docker/make") {
    // a container, an image or a compose project, on one or many computers. it goes on by itself: /docker/jobs
    json spec; std::string what,to; if (const std::string w=dockjobs::spec(str("kind"),j,spec,what);!w.empty()) return reply(400,"Bad Request",{{"error","not valid: \""+w+"\""},{"what",w}});
    std::vector<std::string> ids; if (int st=pick_some(j,ids,to)) return reply(st,"Error",{{"error","unknown"}});
    std::map<std::string,std::string> no; const auto hs=helpers();
    {
      std::lock_guard<std::mutex> lock(mu_);
      for (auto&i:ids) {
        auto h=hs.find(i); auto c=h==hs.end()?conns_.end():conns_.find(h->second.get());
        if (c==conns_.end()) no[i]="offline"; else if (!c->second.dmake) no[i]="too old"; else if (!c->second.docker) no[i]="no docker";
      }
    }
    // a group or the whole room: only the ones with docker, unless there is none
    if (!j.contains("ids")&&str("id").empty()&&str("pc").empty()&&no.size()<ids.size()) {ids.erase(std::remove_if(ids.begin(),ids.end(),[&](const std::string&i){return no.count(i)>0;}),ids.end()); no.clear();}
    const std::string id=dock_.add(by,what,spec,ids,no,now); dock_tick();
    return reply(200,"OK",{{"ok",true},{"job",id},{"computers",ids.size()-no.size()}});
  }
  if (post&&u=="/docker/image/delete") {
    const std::string id=str("id"),i=str("image"); if (id.empty()||i.empty()||i.size()>255) return reply(400,"Bad Request",{{"error","needs \"id\" and \"image\""}});
    fs_ans a=fs_ask(id,true,{{"op","docker_image"},{"image",i}},65000); if (a.why=="unknown container") a={501,"too old",""};
    if (a.st==200||a.st==502) auth_->audit(by,"image "+i.substr(0,100)+" on "+id+" deleted"+(a.st==200?"":" (did not work: "+a.why+")"));
    return a.st==200?reply(200,"OK",{{"ok",true}}):reply(a.st,"Error",{{"error","failed"},{"why",a.why}});
  }
  if (post&&u.rfind("/docker",0)==0) {
    // containers of one computer, through its helper. administrators only (role_for)
    static const std::map<std::string,std::pair<const char*,int>> OPS={{"/docker",{"docker",45000}},{"/docker/stats",{"docker_stats",15000}},{"/docker/log",{"docker_log",25000}},{"/docker/do",{"docker_do",45000}}};
    const auto op=OPS.find(u);
    if (op==OPS.end()) return reply(404,"Not Found",{{"error","unknown"}});
    const std::string id=str("id"),c=str("container"),what=str("what");
    const bool act=u=="/docker/do",one=act||u=="/docker/log";
    if (id.empty()||(one&&(c.size()<12||c.size()>64||c.find_first_not_of("0123456789abcdef")!=std::string::npos))||(act&&what!="start"&&what!="stop"&&what!="restart"&&what!="remove"))
      return reply(400,"Bad Request",{{"error","needs \"id\", \"container\" and \"what\""}});
    json m={{"op",op->second.first}};
    if (one) m["c"]=c;
    if (act) m["what"]=what;
    const bool vols=act&&what=="remove"&&j.contains("volumes")&&j["volumes"]==true,brief=u=="/docker"&&j.contains("brief")&&j["brief"]==true;
    if (vols) m["volumes"]=true;
    if (brief) m["brief"]=true;
    if (u=="/docker/log") m["lines"]=j.contains("lines")&&j["lines"].is_number_integer()?j["lines"].get<int>():500;
    fs_ans a=fs_ask(id,true,m,op->second.second);
    if (a.why=="unknown action") a={501,"too old",""};
    std::string note,nm=clean_message(str("name").substr(0,200),note); for (char&x:nm) if (x=='\n') x=' ';
    const std::string it="container "+(nm.empty()?"":"\""+nm+"\" ")+"("+c.substr(0,12)+") on "+id,end=a.st==200?"":" (did not work: "+(a.why.empty()?"failed":a.why)+")";
    if (act) {if (a.st!=404) auth_->audit(by,it+(what=="stop"?" stopped":what=="start"?" started":what=="remove"?vols?" deleted with its volumes":" deleted":" restarted")+end);}
    else if (a.st==200) {
      bool first; {std::lock_guard<std::mutex> lock(mu_); if (looked_.size()>2000) looked_.clear(); int64_t&t=looked_[by+"\n"+(brief?"*":id)+"\n"+c]; first=!t||now-t>600000; t=now;}
      if (first) auth_->audit(by,one?"log of "+it:brief?"containers of all computers":"containers on "+id);
    }
    if (a.st!=200) return reply(a.st,"Error",{{"error","failed"},{"why",a.why}});
    json got=json::parse(a.data,nullptr,false);
    if (!got.is_object()) return reply(502,"Error",{{"error","failed"}});
    for (auto k:{"type","n","why"}) got.erase(k);
    return reply(200,"OK",got);
  }
  if (post&&(u=="/apps"||u=="/app")) {
    // the programs installed on one computer, to start from; and starting or quitting one
    const std::string id=str("id"),act=str("action"),app=str("app");
    const bool list=u=="/apps",force=j.contains("force")&&j["force"]==true;
    if (!list&&((act!="launch"&&act!="quit")||app.empty()||app.size()>300)) return reply(400,"Bad Request",{{"error","needs \"action\": \"launch\" or \"quit\", and \"app\""}});
    auto run=[&](const std::string&a,const std::string&t){
      const std::vector<ctl_res> v=control({id},a,t);
      return v.empty()?ctl_res{id,404,""}:v[0];
    };
    ctl_res r=run(list?"installed":act=="quit"&&force?"quit_force":act,app);
    json got=json::parse(r.data,nullptr,false);
    if (!got.is_array()) got=json::array();
    bool open=false;
    if (act=="quit"&&!list&&r.st==200) {       // it may ask about unsaved work: look for 3 s whether it went
      const int64_t until=steady_ms()+3000;
      do {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        const ctl_res c=run("app_check",app);
        if (c.st!=200) {r=c; break;}
        const json l=json::parse(c.data,nullptr,false);
        open=l.is_array()&&!l.empty();
      } while (open&&steady_ms()<until);
    }
    const bool waits=act=="launch"&&!list&&!got.empty()&&got[0].is_object()&&got[0].contains("waits")&&got[0]["waits"]==true;
    if (r.st!=404) {
      std::string name=app;
      if (act=="launch"&&!got.empty()&&got[0].is_object()&&got[0].contains("name")&&got[0]["name"].is_string()) name=got[0]["name"].get<std::string>();
      auth_->audit(by,list?"list of installed programs on "+id+" ("+ctl_say(r)+")"
        :(act=="launch"?"start of \"":force?"forced quit of \"":"quit of \"")+name+"\" on "+id+" ("+(open?"still open":waits&&r.st==200?"still starting, or waits for an administrator":ctl_say(r))+")");
    }
    if (r.st!=200) return reply(r.st,"Error",{{"error","failed"},{"why",r.why}});
    if (list) return reply(200,"OK",{{"ok",true},{"programs",got}});
    return reply(200,"OK",{{"ok",true},{"open",open},{"waits",waits}});
  }
  if (post&&u=="/schedule/delete") {
    const std::string id=str("id");
    // a teacher can call off what happens once, and leaves the weekly plans alone
    if (who.role<STAFF) for (auto&s:schedules()) if (s.id==id&&!s.days.empty()) {
      auth_->audit(by,"not allowed for this account: schedule");
      return reply(403,"Forbidden",{{"error","role"}});
    }
    if (!drop_schedule(id).empty()) return reply(404,"Not Found",{{"error","unknown"}});
    auth_->audit(by,"schedule "+id+" deleted");
    return reply(200,"OK",{{"ok",true}});
  }
  if (post&&u=="/control") {
    // one computer ("id"), some of them ("ids"), a group ("group") or every computer ("all")
    const std::string id=str("id"), gid=str("group"), action=str("action");
    const bool all=j.contains("all")&&j["all"]==true,power=action=="shutdown"||action=="reboot";
    std::vector<std::string> some;
    if (j.contains("ids")&&j["ids"].is_array()&&j["ids"].size()<=1000)
      for (auto&x:j["ids"]) if (x.is_string()) some.push_back(x.get<std::string>());
    if ((id.empty()&&gid.empty()&&!all&&some.empty())||(action!="message"&&action!="lock"&&action!="unlock"&&!power))
      return reply(400,"Bad Request",{{"error","needs \"id\", \"ids\", \"group\" or \"all\", and \"action\": \"message\", \"lock\", \"unlock\", \"shutdown\" or \"reboot\""}});
    std::string text,shown;
    if (action=="message") {
      std::string why;
      text=shown=clean_message(str("text"),why);
      if (!why.empty()) return reply(400,"Bad Request",{{"error",why}});
    }
    else if (action=="lock"&&!str("text").empty()) {
      std::string why;
      text=shown=clean_message(str("text"),why,MAX_LOCK_TEXT);
      if (!text.empty()&&!why.empty()) return reply(400,"Bad Request",{{"error",why}});   // only blanks: no message
    }
    if (shown.size()>200) {                   // cut on a character boundary, not inside one
      size_t k=200;
      while (k>0&&((unsigned char)shown[k]&0xC0)==0x80) k--;
      shown=shown.substr(0,k)+"...";
    }
    std::vector<std::string> ids;
    std::string who;
    if (id.empty()&&!all&&gid.empty()) {
      std::vector<std::string> every; std::string x;
      pick("all","",every,x,true);             // only ones that are there
      for (auto&i:every) if (std::find(some.begin(),some.end(),i)!=some.end()) {
        ids.push_back(i);
        if (ids.size()<=20) who+=(who.empty()?"":", ")+i;
      }
      if (ids.empty()) return reply(404,"Not Found",{{"error","unknown id"}});
      if (ids.size()>20) who+=" and "+std::to_string(ids.size()-20)+" more";
    }
    else if (!pick(!id.empty()?"pc":all?"all":"group",!id.empty()?id:gid,ids,who)) return reply(404,"Not Found",{{"error","unknown group"}});
    std::vector<std::string> own;
    if (power&&id.empty()) {schedule s; s.kind="all"; own=own_out(s,ids);}   // as in a schedule: not the server with them
    std::vector<ctl_res> res=control(ids,action,text);
    for (auto&x:own) res.push_back({x,423,""});
    const std::string what=action=="message"?"message to "+who+": \""+shown+"\"":action+" "+who+(shown.empty()?"":": \""+shown+"\"");
    if (!id.empty()) {
      const ctl_res r=res.empty()?ctl_res{id,404,""}:res[0];
      if (r.st!=404&&r.st!=429) auth_->audit(by,what+" ("+ctl_say(r)+")");
      if (r.st==200) {
        log(lvl::info,(action=="message"?"Message sent to ":action=="lock"?"Locked ":action=="unlock"?"Unlocked ":action=="reboot"?"Restart of ":"Shutdown of ")+id);
        return reply(200,"OK",r.why.empty()?json{{"ok",true}}:json{{"ok",true},{"notext",json::array({id})}});
      }
      if (r.st==404) return reply(404,"Not Found",{{"error","unknown id"}});
      if (r.st==403) return reply(403,"Forbidden",{{"error","no-control"}});
      if (r.st==409) return reply(409,"Conflict",{{"error","offline"}});
      if (r.st==429) return reply(429,"Too Many Requests",{{"error","too soon"}});
      if (r.st==501) return reply(501,"Not Implemented",{{"error","old agent"}});
      if (r.st==502) return reply(502,"Bad Gateway",{{"error","failed"},{"why",r.why}});
      return reply(504,"Gateway Timeout",{{"error","no answer"}});
    }
    json done=json::array(),failed=json::array(),notext=json::array();   // locked, but not showing the message
    std::string bad;
    for (auto&r:res) {
      if (r.st==200) {
        done.push_back(r.id);
        if (!r.why.empty()) {notext.push_back(r.id); bad+="; "+r.id+": "+ctl_say(r);}
        continue;
      }
      failed.push_back({{"id",r.id},{"st",r.st},{"why",r.why}});
      bad+="; "+r.id+": "+ctl_say(r);
    }
    auth_->audit(by,what+" ("+std::to_string(done.size())+" of "+std::to_string(res.size())+" done"+bad+")");
    log(lvl::info,(action=="message"?"Message to ":action=="lock"?"Lock ":action=="unlock"?"Unlock ":action=="reboot"?"Restart of ":"Shutdown of ")+who+": "+std::to_string(done.size())+" of "+std::to_string(res.size())+" done");
    return reply(200,"OK",{{"ok",true},{"done",done},{"failed",failed},{"notext",notext}});
  }
  if (!post&&u=="/snapshot") {
    // the dashboard polls this once a second (same port and certificate as the page)
    std::string body;
    {std::lock_guard<std::mutex> lock(mu_); body=who.role>=STAFF?snap_:snap_t_;}
    if (body.empty()) body=json{{"type","snapshot"},{"ts",now},{"machines",json::array()},{"removed",json::array()}}.dump();
    head["Content-Type"]="application/json";
    return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,body);
  }
  if (!post&&(u=="/timeline"||u.rfind("/timeline?",0)==0)) {
    tl_query q;
    auto param=[&](const std::string&k){
      std::string v;
      for (size_t p=u.find('?');p!=std::string::npos;) {
        const size_t e=u.find('&',p+1);
        const std::string kv=u.substr(p+1,e==std::string::npos?e:e-p-1);
        if (kv.rfind(k+"=",0)==0&&url_dec(kv.substr(k.size()+1),v)) return v;
        p=e;
      }
      return std::string();
    };
    q.plain=who.role<STAFF;
    q.cat=param("cat"); q.pc=param("pc"); q.text=param("q"); q.day=param("day");
    const std::string from=param("before");
    if (from.size()>15||from.find_first_not_of("0123456789")!=std::string::npos||(!q.day.empty()&&!shaped(q.day,"dddd-dd-dd"))||q.text.size()>200)
      return reply(400,"Bad Request",{{"error","bad query"}});
    if (!from.empty()) q.before=std::stoull(from);
    uint64_t next=0;
    json a=json::array();
    for (auto&e:read_timeline(exe_dir()+"/audit.log",q,next)) a.push_back({{"t",e.time},{"by",e.by},{"cat",e.cat},{"ev",e.ev},{"pc",e.pc},{"what",e.what}});
    return reply(200,"OK",{{"entries",a},{"next",next}});
  }
  const std::string hp="/history?id=";
  if (!post&&u.compare(0,hp.size(),hp)==0) {
    std::string id;
    // only ids the server has already seen; anything else is 404
    if (url_dec(u.substr(hp.size()),id)&&hist_->has(id))
      return reply(200,"OK",hist_->series(id));
    return reply(404,"Not Found",{{"error","unknown id"}});
  }
  if (!post&&u.compare(0,10,"/trend?id=")==0) {
    const size_t e=u.find("&r="); std::string id;
    if (e==std::string::npos||!url_dec(u.substr(10,e-10),id)) return reply(400,"Bad Request",{{"error","bad query"}});
    {std::lock_guard<std::mutex> lock(mu_); if (!mah_.count(id)||removed_.count(id)) return reply(404,"Not Found",{{"error","unknown id"}});}
    json o=trend_.get(id,u.substr(e+3),now); if (o.is_null()) return reply(400,"Bad Request",{{"error","bad range"}});
    o["ok"]=true; return reply(200,"OK",o);
  }
    const std::string fp="/frame?id=";
  if (!post&&u.compare(0,fp.size(),fp)==0) {
    std::string id;
    if (!url_dec(u.substr(fp.size()),id)) return reply(404,"Not Found",{{"error","unknown id"}});
    frame_t f; int fst=200;
    {
      std::lock_guard<std::mutex> lock(mu_);
      if (!mah_.count(id)||removed_.count(id)) fst=404;
      else {auto it=frames_.find(id); if (it==frames_.end()) fst=204; else f=it->second;}
    }
    if (fst==404) return reply(404,"Not Found",{{"error","unknown id"}});
    if (fst==204) return std::make_shared<ix::HttpResponse>(204,"No Content",ix::HttpErrorCode::Ok,head,"");
    head["Content-Type"]="image/jpeg";        // Cache-Control: no-store is already set at the top of http()
    head["X-Seq"]=std::to_string(f.seq);      // lets the dashboard count real fps
    return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,f.jpg);
  }
  const std::string tp="/thumb?id=";
  if (!post&&u.compare(0,tp.size(),tp)==0) {
    std::string id,jpg;
    if (url_dec(u.substr(tp.size()),id)) {
      std::lock_guard<std::mutex> lock(mu_);
      auto it=thumbs_.find(id);
      if (it!=thumbs_.end()&&!removed_.count(id)) jpg=it->second.f.jpg;
    }
    if (jpg.empty()) return reply(404,"Not Found",{{"error","no preview"}});
    head["Content-Type"]="image/jpeg";
    return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,jpg);
  }
  if (!post&&u=="/layout.json") {
    // seat map: only this exact path, read from the folder that holds the server executable
    std::string lp=exe_dir()+"/layout.json";
    std::error_code ec;
    auto sz=std::filesystem::file_size(lp,ec);
    if (!ec&&sz>0&&sz<=256*1024) {
      head["Content-Type"]="application/json";
      return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,read_f(lp));
    }
  }
  return reply(404,"Not Found",{{"error","not found"}});
}

std::string core::pin() const {std::lock_guard<std::mutex> lock(mu_); return tls_.fp.empty()?std::string():fp_pin(tls_.fp);}

netif core::net() const {std::lock_guard<std::mutex> lock(mu_); return net_;}

std::vector<alert> core::alerts() const {
  std::lock_guard<std::mutex> lock(mu_);
  return alerts_;
}
std::vector<mah> core::machines() const {
  std::lock_guard<std::mutex> lock(mu_);
  std::vector<mah> v;
  for (auto&[id,m]:mah_) {
    v.push_back(m);
    auto it=meta_.find(id);
    if (it!=meta_.end()) {v.back().name=it->second.name; v.back().desc=it->second.desc;}
    auto l=lock_.find(id);
    v.back().locked=l!=lock_.end()&&l->second;
    v.back().dev=dev_json(id);
    if (auto x=maint_.find(id);x!=maint_.end()) {v.back().maint=true; v.back().maint_text=x->second.text;}
    auto sp=specs_.find(id);
    if (sp!=specs_.end()) {
      v.back().cpu_model=sp->second.cpu_model;
      v.back().cores=sp->second.cores;
      v.back().ram_tot_mb=sp->second.ram_tot_mb;
      v.back().remote=sp->second.remote;
      v.back().input=sp->second.input;
      v.back().draw=sp->second.draw;
      v.back().block=sp->second.block;
      v.back().focus=sp->second.focus;
    }
    auto h=hits_.find(id);
    if (h!=hits_.end()) {v.back().hit=h->second.app; v.back().hit_why=h->second.why; v.back().hit_at=h->second.at; v.back().hit_site=h->second.site;}
    if (auto b=bad_.find(id);b!=bad_.end()) {v.back().crashes=(int)b->second.sys.size(); v.back().hangs=(int)b->second.app.size(); if (!b->second.sys.empty()) v.back().crash_at=b->second.sys.back();}
    auto a=addr_.find(id);
    auto w=a==addr_.end()?web_seen_.end():web_seen_.find(a->second);
    v.back().web=w!=web_seen_.end()&&now_ms()-w->second<3600000;
    if (auto s=starts_.find(id);s!=starts_.end()) {v.back().as=s->second.old?"old":s->second.why=="own"?"own":s->second.on?"on":"off"; v.back().as_why=s->second.why;}
    if (m.os=="windows"&&m.l_s>=started_) {
      auto s=websets_.find(id); auto&x=v.back();
      const bool own=a!=addr_.end()&&(is_loopback(a->second)||(!net_.net_ip.empty()&&a->second==net_.net_ip));
      if (own||s==websets_.end()) x.ws=own?"own":"old";
      else {
        const webset&q=s->second; const bool slow=q.since&&now_ms()-q.since>240000;
        if (!own&&!ca_fp_.empty()) {
          auto c=a==addr_.end()?ca_seen_.end():ca_seen_.find(a->second);
          x.ws_ca=c==ca_seen_.end()||c->second.fp!=ca_fp_||now_ms()-c->second.at>60000?"no":c->second.ff?"ff":"ok";
        }
        x.ws_guard=q.guard; x.ws_why=slow?"no answer":q.why.empty()?q.failed:q.why;
        x.ws=q.since&&!slow?"run":q.on?"ok":!q.why.empty()?"no":!x.ws_why.empty()?"bad":"todo";
      }
    }
  }
  return v;
}

// dashboards: teacher sessions that asked for data in the last 5 s
int core::dash_count() const {return auth_?auth_->active(now_ms(),5000):0;}

int core::agent_count() const {
  if (!run_||!wsr_) return 0;
  std::lock_guard<std::mutex> lock(mu_);
  int n=0;
  for (const auto&c:wsr_->getClients()) {auto it=conns_.find(c.get()); if (it!=conns_.end()&&it->second.authed&&!it->second.helper) n++;}
  return n;
}

std::vector<std::string> core::abnormal(const std::string&id,int64_t now) const {
  return hist_?hist_->abnormal(id,now):std::vector<std::string>{};
}
bool core::learning(const std::string&id,int64_t now) const {return hist_&&hist_->learning(id,now);}
