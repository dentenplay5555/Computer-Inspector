// the teacher's screen on the students' computers (README "Showing your screen", common/show_proto.hpp).
// the dashboard sends pictures over a websocket on its own port; every computer gets the newest one
// once it has shown the one before, so a slow connection skips pictures and delays nobody else.
// only the last picture is kept, in memory, while it is shown
#include "core.hpp"
#include "common/show_proto.hpp"
#include <ixwebsocket/IXWebSocketServer.h>
#include <chrono>
using nlohmann::json;
static constexpr size_t MAX_SHARES=8;
static int64_t now_s() {return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
static int64_t wall_ms() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}

void core::share_open(const std::shared_ptr<ix::WebSocket>&ws,const std::string&ip,const std::string&token,const std::string&origin,const std::string&host) {
  auth::who me;
  if (auth_&&origin=="https://"+host) me=auth_->session(token,wall_ms());
  if (!me) {ws->close(4401,"login"); return;}
  std::lock_guard<std::mutex> lock(mu_);
  rshare s;
  s.view=ws; s.by=me.name; s.ip=ip; s.token=token;
  shares_[++share_n_]=std::move(s);          // nothing happens until it says for whom
}
void core::share_msg(const ix::WebSocket&ws,const std::string&data,bool binary) {
  int id=0; std::shared_ptr<ix::WebSocket> view; bool begun=false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&[k,s]:shares_) if (s.view.get()==&ws) {id=k; view=s.view; begun=s.since!=0;}
    if (!id) return;
    if (binary) {
      if (!begun||!shp::jpg_ok(data.data(),data.size())) return;
      auto&s=shares_[id];
      s.pic=std::make_shared<const std::string>(shp::pack(++s.seq,data));
    }
  }
  if (binary) {
    share_pump(id);
    view->send(R"({"type":"next"})");        // the browser waits for this: it never sends faster than the server takes
    return;
  }
  if (data.size()>1024) return;
  const json j=json::parse(data,nullptr,false);
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  if (!j.is_object()) return;
  const std::string type=str("type");
  if (type=="start"&&!begun) {
    const std::string kind=str("kind"),target=str("target");
    std::vector<std::string> ids; std::string who;
    if ((kind!="all"&&kind!="group"&&kind!="pc")||!pick(kind,target,ids,who)) {share_end(id,4404,"unknown target"); return;}
    std::string by; bool many=false;
    {
      std::lock_guard<std::mutex> lock(mu_);
      auto it=shares_.find(id);
      if (it==shares_.end()) return;
      size_t n=0;
      for (auto&[k,s]:shares_) n+=s.since!=0;
      many=n>=MAX_SHARES||(kind=="pc"&&!mah_.count(target));
      if (!many) {auto&s=it->second; s.kind=kind; s.target=target; s.who=who; s.since=wall_ms(); s.t0=now_s(); by=s.by+" ("+s.ip+")";}
    }
    if (many) {share_end(id,4429,"too many"); return;}
    auth_->audit(by,"screen shown to "+who);
    log(lvl::info,"Screen of "+by+" is shown to "+who);
    share_tick();
    view->send(json{{"type","next"},{"id",id}}.dump());
  }
  else if (type=="again"&&begun) {           // back to those who closed it
    {
      std::lock_guard<std::mutex> lock(mu_);
      for (auto&[k,p]:shares_[id].pcs) if (p.st=="closed"||p.st=="fail") p.st="";
    }
    share_tick();
  }
}
// who should see it now: computers that came, left, or were put under maintenance. every second
void core::share_tick() {
  struct job {int id; std::string kind,target,token; std::vector<std::string> ids;};
  std::vector<job> js; std::vector<int> out;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (shares_.empty()) return;
    for (auto&[k,s]:shares_) js.push_back({k,s.kind,s.target,s.token,{}});
  }
  for (auto&x:js) {
    std::string who;
    if (!auth_->session(x.token,wall_ms())) out.push_back(x.id);
    else if (!x.kind.empty()) pick(x.kind,x.target,x.ids,who);
  }
  for (int id:out) share_end(id,4401,"login ended");
  std::vector<std::shared_ptr<ix::WebSocket>> all;
  if (wsr_) for (const auto&c:wsr_->getClients()) all.push_back(c);
  std::vector<std::shared_ptr<ix::WebSocket>> on,off;
  {
    std::lock_guard<std::mutex> lock(mu_);
    std::map<std::string,std::pair<std::shared_ptr<ix::WebSocket>,const conn*>> here;
    for (const auto&c:all) {
      auto it=conns_.find(c.get());
      if (it!=conns_.end()&&it->second.authed&&!it->second.helper) here[it->second.id]={c,&it->second};
    }
    for (auto&x:js) {
      auto sh=shares_.find(x.id);
      if (sh==shares_.end()||!sh->second.since) continue;
      auto&s=sh->second;
      const std::set<std::string> want(x.ids.begin(),x.ids.end());
      for (auto it=s.pcs.begin();it!=s.pcs.end();) {
        if (want.count(it->first)&&!removed_.count(it->first)) {++it; continue;}
        if (it->second.st=="on"||it->second.st=="wait") if (auto w=it->second.ws.lock()) off.push_back(w);
        it=s.pcs.erase(it);
      }
      for (const auto&id:x.ids) {
        if (!mah_.count(id)||removed_.count(id)) continue;
        auto&p=s.pcs[id];
        const auto h=here.find(id);
        if (h==here.end()) {p={}; p.st="off"; continue;}
        if (p.ws.lock()!=h->second.first) {p={}; p.ws=h->second.first;}   // a new connection
        const conn&c=*h->second.second;
        if (p.st=="wait"&&now_s()-p.at>20) {p.st="fail"; p.why="no answer"; off.push_back(h->second.first);}
        if (!p.st.empty()&&p.st!="old"&&p.st!="busy"&&p.st!="off") continue;
        if (!c.show) {p.st="old"; continue;}
        // the teacher's own computer would show itself in itself
        if (x.kind!="pc"&&c.ip==s.ip&&c.ip!="127.0.0.1") {p.st="self"; continue;}
        bool taken=false;
        for (auto&[k,o]:shares_) if (k!=x.id) if (auto q=o.pcs.find(id);q!=o.pcs.end()&&(q->second.st=="on"||q->second.st=="wait")) taken=true;
        if (taken) {p.st="busy"; continue;}
        p.st="wait"; p.why.clear(); p.at=now_s(); p.sent=0; p.busy=false;
        on.push_back(h->second.first);
      }
    }
  }
  for (auto&c:off) c->send(R"({"type":"show","on":false})");
  for (auto&c:on) c->send(R"({"type":"show","on":true})");
}
void core::share_pump(int id) {
  std::vector<std::shared_ptr<ix::WebSocket>> to; std::shared_ptr<const std::string> pic;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=shares_.find(id);
    if (it==shares_.end()||!it->second.pic) return;
    auto&s=it->second;
    pic=s.pic;
    for (auto&[k,p]:s.pcs) if (p.st=="on"&&!p.busy&&p.sent!=s.seq) if (auto w=p.ws.lock()) {p.busy=true; p.sent=s.seq; to.push_back(w);}
  }
  for (auto&w:to) w->sendBinary(*pic);
}
// from an agent that signed in as pc
void core::share_agent(const ix::WebSocket&ws,const std::string&pc,const json&j) {
  auto str=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
  int id=0; std::string told;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto&[k,s]:shares_) {
      auto it=s.pcs.find(pc);
      if (it==s.pcs.end()||it->second.ws.lock().get()!=&ws) continue;
      auto&p=it->second;
      if (str("type")=="show_ack") {
        if (p.st!="on"||!j.contains("n")||!j["n"].is_number_unsigned()||j["n"]!=p.sent) continue;
        p.busy=false;
      } else {
        const std::string st=str("st");
        if ((p.st!="wait"&&p.st!="on")||(st!="on"&&st!="closed"&&st!="fail")) continue;
        if (st=="on"&&p.st=="on") continue;
        p.st=st; p.why=st=="fail"?str("why").substr(0,200):""; p.sent=0; p.busy=false;
        if (st=="closed") told="closed the window with the teacher's screen";
        else if (st=="fail") told="cannot show the teacher's screen: "+p.why;
      }
      id=k; break;
    }
  }
  if (!told.empty()) auth_->audit("system","screen on "+pc+": "+told);
  if (id) share_pump(id);
}
void core::share_end(int id,int code,const std::string&why) {
  rshare s;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=shares_.find(id);
    if (it==shares_.end()) return;
    s=std::move(it->second);
    shares_.erase(it);
  }
  for (auto&[k,p]:s.pcs) if (p.st=="on"||p.st=="wait") if (auto w=p.ws.lock()) w->send(R"({"type":"show","on":false})");
  if (s.since) auth_->audit(s.by+" ("+s.ip+")","screen no longer shown to "+s.who+" ("+std::to_string(now_s()-s.t0)+" s)");
  if (code) s.view->close((uint16_t)code,why);
}
json core::share_json() const {
  json a=json::array();
  std::lock_guard<std::mutex> lock(mu_);
  for (auto&[k,s]:shares_) if (s.since) {
    json pcs=json::object();
    for (auto&[id,p]:s.pcs) pcs[id]={{"st",p.st},{"why",p.why}};
    a.push_back({{"id",k},{"by",s.by},{"since",s.since},{"kind",s.kind},{"target",s.target},{"pcs",pcs}});
  }
  return a;
}
