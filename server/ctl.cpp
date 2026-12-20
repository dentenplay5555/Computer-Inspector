// Limited host control, server side (guide section 5).
// Routes: POST /ctl/prepare, POST /ctl/confirm, GET /ctl/result?cid=...
// All of them need a teacher session (checked by core::http before this is called).
// Lock order: mu_ and ctl_mu_ are never held together.
#include "core.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <ixwebsocket/IXWebSocketServer.h>
#include "agent/json.hpp"
#include "common/keys.hpp"
using json=nlohmann::json;

namespace {
constexpr int64_t TOKEN_TTL_MS=60000;        // prepare -> confirm window
constexpr int64_t CMD_TTL_MS=10000;          // ttl sent to the agent
constexpr int64_t RESULT_KEEP_MS=120000;     // results live only in memory, this long
constexpr size_t  MAX_PENDING=32;
constexpr size_t  MAX_RESULTS=200;
constexpr size_t  PER_SESSION_PER_MIN=12;    // guide 5: rate limit per teacher session
constexpr size_t  PER_MACHINE_PER_MIN=4;     // guide 5: rate limit per computer
constexpr size_t  MAX_TEXT_CP=200, MAX_TEXT_BYTES=800;

int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool known_act(const std::string&a) {return a=="msg"||a=="lock";}    // the allowlist (add the others later)
bool valid_cid(const std::string&s) {
  if (s.empty()||s.size()>40) return false;
  for (unsigned char c:s) if (!(std::isalnum(c)||c=='-')) return false;
  return true;
}
// the session is never stored, only this fingerprint of its cookie
std::string fp_of(const std::string&token) {return hmac_hex("ci-ctl-session",token);}
bool good_text(const std::string&s) {
  if (s.empty()||s.size()>MAX_TEXT_BYTES) return false;
  size_t cp=0; bool vis=false;
  for (unsigned char c:s) {
    if ((c&0xC0)!=0x80) cp++;
    if (c==0x7F||(c<0x20&&c!='\n'&&c!='\t'&&c!='\r')) return false;
    if (c!=' '&&c!='\n'&&c!='\t'&&c!='\r') vis=true;
  }
  return cp<=MAX_TEXT_CP&&vis;
}
// one line for audit.log: control characters become spaces, cut on a character boundary
std::string safe_text(std::string s,size_t max) {
  for (auto&ch:s) if ((unsigned char)ch<0x20||(unsigned char)ch==0x7F) ch=' ';
  if (s.size()>max) {
    size_t n=max;
    while (n>0&&(((unsigned char)s[n])&0xC0)==0x80) n--;
    s.resize(n); s+="...";
  }
  return s;
}
bool good_why(const std::string&w) {
  static const char* ok[]={"denied_policy","bad_args","expired","unsupported_os","failed","busy"};
  for (auto s:ok) if (w==s) return true;
  return false;
}
}  // namespace

// finds the agent like send_stream(): copy the shared_ptr under mu_, send outside it
bool core::ctl_send(const std::string&id,const std::string&payload) {
  std::vector<std::shared_ptr<ix::WebSocket>> to;
  if (wsr_) for (const auto&c:wsr_->getClients()) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it=conns_.find(c.get());
    if (it!=conns_.end()&&it->second.authed&&it->second.id==id) to.push_back(c);
  }
  for (auto&w:to) w->send(payload);
  return !to.empty();
}

// an ack from a signed-in agent. It counts only for a command that was sent to THAT agent.
void core::ctl_ack(const std::string&agent_id,const std::string&ip,const std::string&cid,bool ok,const std::string&why) {
  if (!valid_cid(cid)) return;
  std::string act,w;
  {
    std::lock_guard<std::mutex> l(ctl_mu_);
    auto it=ctl_res_.find(cid);
    if (it==ctl_res_.end()||it->second.done||it->second.id!=agent_id) return;
    w=ok?std::string():(good_why(why)?why:std::string("failed"));   // text from an agent never reaches the log as is
    it->second.done=true; it->second.ok=ok; it->second.why=w;
    act=it->second.act;
  }
  if (auth_) auth_->audit(ip,"ctl "+act+" "+agent_id+" by teacher -> "+(ok?std::string("ok"):w));
}

// returns the http status; out is the json body
int core::ctl_route(const std::string&u,bool post,const std::string&body,const ix::WebSocketHttpHeaders&h,
                    const std::string&ip,const std::string&token,std::string&out) {
  auto dump=[](const json&x){return x.dump(-1,' ',false,json::error_handler_t::replace);};
  auto fail=[&](int code,const char*e){out=dump(json{{"error",e}}); return code;};
  const std::string sid=fp_of(token);
  json j;
  try {
    if (post) {
      // CSRF (guide 5): a custom header (a cross-site form or fetch cannot add it without a CORS
      // preflight, which this server never allows) and, when the browser sends one, a same-site Origin
      auto xc=h.find("X-CI-Token");
      if (xc==h.end()||xc->second!="ci-dashboard") return fail(403,"csrf");
      auto og=h.find("Origin");
      if (og!=h.end()) {
        auto ho=h.find("Host");
        if (ho==h.end()||og->second!="https://"+ho->second) return fail(403,"csrf");
      }
      j=json::parse(body,nullptr,false);
      if (j.is_discarded()||!j.is_object()) return fail(400,"not a JSON object");
    }
    auto sget=[&](const char*k){return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();};
    const int64_t now=steady_ms();
    auto purge=[&](int64_t n){                      // call with ctl_mu_ held
      ctl_pend_.erase(std::remove_if(ctl_pend_.begin(),ctl_pend_.end(),[&](const ctl_pend&p){return p.exp<=n;}),ctl_pend_.end());
      for (auto it=ctl_res_.begin();it!=ctl_res_.end();) {
        if (n-it->second.t0>RESULT_KEEP_MS) it=ctl_res_.erase(it); else ++it;
      }
      for (auto it=ctl_rate_.begin();it!=ctl_rate_.end();) {
        auto&dq=it->second;
        while (!dq.empty()&&n-dq.front()>60000) dq.pop_front();
        if (dq.empty()) it=ctl_rate_.erase(it); else ++it;
      }
    };
    // known, not removed, and sending data in the last 30 s (same rule as status "offline")
    auto machine=[&](const std::string&id,std::string&name)->int{
      std::lock_guard<std::mutex> l(mu_);
      auto it=mah_.find(id);
      if (it==mah_.end()||removed_.count(id)) return 404;
      if (now_ms()-it->second.l_s>30000) return 409;
      auto mt=meta_.find(id);
      name=(mt!=meta_.end()&&!mt->second.name.empty())?mt->second.name:id;
      return 200;
    };

    if (post&&u=="/ctl/prepare") {
      std::string id=sget("id"),act=sget("act");
      if (id.empty()||id.size()>64||!known_act(act)) return fail(400,"bad request");
      std::string text;
      json args=json::object();
      if (act=="msg") {
        const json*a=j.contains("args")?&j["args"]:nullptr;
        if (!a||!a->is_object()||a->size()!=1||!a->contains("text")||!(*a)["text"].is_string()) return fail(400,"bad args");
        text=(*a)["text"].get<std::string>();
        if (!good_text(text)) return fail(400,"bad text");
        args["text"]=text;
      } else if (j.contains("args")&&!(j["args"].is_object()&&j["args"].empty())) return fail(400,"bad args");
      std::string name;
      int mc=machine(id,name);
      if (mc==404) return fail(404,"unknown id");
      if (mc==409) return fail(409,"offline");
      std::string tk=rand_hex(16);                          // OS random numbers
      if (tk.empty()) return fail(500,"random failed");
      {
        std::lock_guard<std::mutex> l(ctl_mu_);
        purge(now);
        if (ctl_pend_.size()>=MAX_PENDING) return fail(429,"too many pending");
        ctl_pend_.push_back({tk,sid,id,act,text,now+TOKEN_TTL_MS});
      }
      out=dump(json{{"token",tk},{"id",id},{"name",name},{"act",act},{"args",args},{"expires_s",TOKEN_TTL_MS/1000}});
      return 200;
    }

    if (post&&u=="/ctl/confirm") {
      std::string tk=sget("token");
      if (tk.empty()||tk.size()>128) return fail(400,"bad request");
      ctl_pend p;
      bool found=false;
      {
        std::lock_guard<std::mutex> l(ctl_mu_);
        purge(now);
        for (size_t i=0;i<ctl_pend_.size();i++)
          if (same_secret(ctl_pend_[i].token,tk)&&ctl_pend_[i].sid==sid) {   // constant-time compare, same session only
            p=ctl_pend_[i]; ctl_pend_.erase(ctl_pend_.begin()+i); found=true; break;   // single use
          }
      }
      if (!found) return fail(404,"unknown or expired token");
      std::string name;
      int mc=machine(p.id,name);
      if (mc==404) return fail(404,"unknown id");
      if (mc==409) return fail(409,"offline");
      std::string cid="c"+rand_hex(12);
      if (cid.size()<2) return fail(500,"random failed");
      {
        std::lock_guard<std::mutex> l(ctl_mu_);
        purge(now);
        auto&sd=ctl_rate_["s:"+sid];
        auto&md=ctl_rate_["m:"+p.id];
        if (sd.size()>=PER_SESSION_PER_MIN||md.size()>=PER_MACHINE_PER_MIN) return fail(429,"too many commands");
        if (ctl_res_.size()>=MAX_RESULTS) return fail(429,"too many results");
        sd.push_back(now); md.push_back(now);
        ctl_res_[cid]={p.sid,p.id,p.act,now,CMD_TTL_MS,false,false,std::string()};
      }
      json args=json::object();
      if (p.act=="msg") args["text"]=p.text;
      json cmd={{"type","ctl"},{"cid",cid},{"act",p.act},{"ttl",CMD_TTL_MS},{"args",args}};
      if (!ctl_send(p.id,dump(cmd))) {
        std::lock_guard<std::mutex> l(ctl_mu_);
        ctl_res_.erase(cid);
        return fail(409,"offline");
      }
      if (auth_) auth_->audit(ip,"ctl "+p.act+" "+p.id+" by teacher -> sent"+
                                 (p.act=="msg"?" text=\""+safe_text(p.text,60)+"\"":std::string()));
      out=dump(json{{"cid",cid}});
      return 200;
    }

    const std::string rp="/ctl/result?cid=";
    if (!post&&u.compare(0,rp.size(),rp)==0) {
      std::string cid=u.substr(rp.size());
      if (!valid_cid(cid)) return fail(404,"unknown");
      std::lock_guard<std::mutex> l(ctl_mu_);
      auto it=ctl_res_.find(cid);
      if (it==ctl_res_.end()||it->second.sid!=sid) return fail(404,"unknown");   // only the session that sent it
      const ctl_res&r=it->second;
      const char*st=r.done?(r.ok?"ok":"denied"):(now-r.t0>r.ttl+5000?"timeout":"pending");
      out=dump(json{{"state",st},{"why",r.why}});
      return 200;
    }
  } catch (const std::exception&) {
    return fail(400,"bad request");
  }
  return fail(404,"not found");
}
