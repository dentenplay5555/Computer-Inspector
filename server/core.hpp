#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <map>
#include <set>
#include <vector>
#include "netinfo.hpp"
#include "history.hpp"
#include "aiuse.hpp"
#include "api.hpp"
#include "monitor.hpp"
#include "notify.hpp"
#include "tlscert.hpp"
#include "agentkeys.hpp"
#include "auth.hpp"
#include "alerts.hpp"
#include "webfilter.hpp"
#include "webca.hpp"
#include "outbox.hpp"
#include "updates.hpp"
#include "chat.hpp"
#include "poll.hpp"
#include "works.hpp"
#include "shots.hpp"
#include "cases.hpp"
#include "comply.hpp"
#include "topo.hpp"
#include "trends.hpp"
#include "wear.hpp"
#include "lesson.hpp"
#include "inventory.hpp"
#include "dockjobs.hpp"
#include "software.hpp"
#include "common/stream_proto.hpp"
#include "common/remote_proto.hpp"
#include "common/helper_proto.hpp"
#include <ixwebsocket/IXHttp.h>
#include "agent/json.hpp"

namespace ix { class WebSocketServer; class HttpServer; class WebSocket; }

// latest numbers reported by one agent
struct mah {
  std::string id,ip,os;
  std::string name,desc;   // set by the teacher on the dashboard (machines.json); may be empty
  std::string cpu_model;   // copied from specs_ when making a dashboard snapshot
  int16_t cores=0;
  uint64_t ram_tot_mb=0;
  bool remote=false;       // its agent offers the full-resolution view
  bool input=false;        // and the mouse and keyboard
  bool draw=false;         // and drawing on its screen
  bool locked=false;       // the teacher keeps it locked (classroom lock)
  bool block=false;        // its agent closes blocked programs
  std::string focus="old"; // focus mode: "" can hide windows, else why not
  std::string hit,hit_why; int64_t hit_at=0;   // the last blocked program there, why it could not be closed, when
  bool hit_site=false;     // it was a website
  std::string ws_ca;                         // certificate for the blocked page: "" is off, no, ff: firefox was not restarted since, ok
  std::string ws,ws_why; bool ws_guard=false;   // set up for the filter: "" is no windows, old, own, no, todo, run, bad or ok
  bool web=false;          // it looks up names through the website filter
  std::string as,as_why;   // does its agent start by itself: "" is not known, old, own, on, off
  bool helper=false;       // its helper is connected (remote terminal)
  bool wake=false;         // its hardware address is known (Wake on LAN)
  bool sw=false;           // its helper can install software
  bool svc=false;          // its helper can manage services
  bool docker=false;       // and has found docker there
  bool fs=false,hfs=false; // the file manager works there, through the agent and through the helper
  double cpu=0,ram=0,disk=0,rx=0,tx=0;
  nlohmann::json dev;                        // microphone, camera and usb storage that are off, and whether that worked; null: all are on
  bool maint=false; std::string maint_text;    // under maintenance, and why
  bool look=false;         // its agent answers questions about programs, network and inventory
  nlohmann::json health;   // {up,temp,bat:{per,health,cycles,plug}}, what it knows of that
  int crashes=0,hangs=0; int64_t crash_at=0;   // in the last 30 days: the system, programs; when the system last did
  int64_t l_s=0;
};

enum class lvl { info, warn, err };

int64_t now_ms();
const char* status_of(const mah&m,int64_t n); // "ok", "warn", "crit" or "offline"

// owns the agent websocket server (ws_port) and the dashboard http server (http_port)
// shared by the console server and the gui so both behave the same
class core {
public:
  int ws_port=8080, http_port=8081;
  std::function<void(lvl,const std::string&)> on_log;
  // called once a second from the tick thread, after the snapshot went to the dashboards
  std::function<void(const std::vector<mah>&,int64_t)> on_tick;
  // history / baseline settings; read once, on the first start()
  hist_cfg hist;
  // how old a pc's key may get before the server hands it a new one (it must be online)
  int64_t rotate_ms=24LL*60*60*1000;

  core();
  ~core();
  // detects the lan address, starts both servers and the tick thread
  // returns false and fills err when a port cannot be opened
  bool start(std::string&err);
  void stop();
  bool running() const {return run_;}

  netif net() const;
  // what agents need to trust this server: the first 128 bits of the certificate's
  // sha-256, e.g. "3fa2-91bc-…" (empty before the first start())
  std::string pin() const;
  std::vector<mah> machines() const;
  // group alerts from the newest tick (a whole group offline, busy, ...); empty before start()
  std::vector<alert> alerts() const;
  int dash_count() const;
  int agent_count() const;
  // takes a computer off the list (dashboards, the window), online or not. its data is then
  // ignored until restore(); its history and baseline are kept. "" when done, else "unknown"
  std::string forget(const std::string&id);
  // puts a removed computer back
  std::string restore(const std::string&id);
  // removed ones only: takes it off that list too. it shows again when its agent connects
  std::string forget_forever(const std::string&id);
  // removed ones only: refuses its id, address and network cards on the agents' port until unban()
  struct ban {std::string key,id,name,ip; std::vector<std::string> macs; std::string by; int64_t at=0,tried=0;};
  std::string ban_pc(const std::string&id,const std::string&by,ban&b);
  std::string unban(const std::string&key,ban&b);
  std::vector<ban> bans() const;
  // display name and description (empty clears). "" when done, else "unknown" or "too long"
  std::string set_meta(const std::string&id,const std::string&name,const std::string&desc);
  struct removed_pc {std::string id,name; int64_t at=0;};   // at: last seen
  std::vector<removed_pc> removed() const;
  // the browser is on this computer (loopback, or this computer's own lan address)
  bool is_local(const std::string&ip) const;
  // abnormal values ("cpu", "rx", "tx") and learning state; empty/false before the first start()
  std::vector<std::string> abnormal(const std::string&id,int64_t now) const;
  bool learning(const std::string&id,int64_t now) const;

  // joining: the key typed once on each new pc (empty before the first start())
  std::string join_key() const;
  std::string new_join_key();        // old one stops working for new pcs; joined pcs keep going
  // forgets the pc's key and disconnects it: it must join again. false when it never joined.
  bool revoke_key(const std::string&id);
  bool joined(const std::string&id) const;

  // host control (README "Host control"): action "message" (with text), "lock" or "unlock",
  // to all of these computers at once. waits up to 4 s for their answers. st: 200 done,
  // 403 refused (--no-control), 404 unknown, 409 offline, 429 too soon, 501 the agent is from
  // before the classroom lock, 502 failed on the pc (why says how), 504 no answer.
  // unlocking an offline computer is 200: it is not locked again when it comes back.
  // "lock" may have a text too, shown on the cover. 200 with why: locked, but without it
  // only schedules use "warn" (a message without the rate limit), "shutdown" and "reboot".
  // "programs" asks what is open there, for a block list
  struct ctl_res {std::string id; int st=0; std::string why,data={};};   // data: json for "programs"
  std::vector<ctl_res> control(const std::vector<std::string>&ids,const std::string&action,const std::string&text);

  // the teacher's groups of computers; one computer may be in several
  struct pc_group {std::string id,name; std::vector<std::string> ids;};
  std::vector<pc_group> groups() const;
  // id "" makes a new one (and sets id). "" when done, else "unknown", "no name", "too long",
  // "name taken" or "too many"
  std::string set_group(std::string&id,const std::string&name,const std::vector<std::string>&ids);
  std::string drop_group(const std::string&id);   // "" or "unknown". its schedules and block lists go too

  // shutdown or restart at a set time, on this server's clock (README "Scheduled shutdown").
  // a time that passed while the server was off or asleep is skipped, never made up for
  struct schedule {
    std::string id,action;                 // "s1"; "shutdown" or "reboot"
    std::string kind,target;               // "pc" + computer id, "group" + group id, or "all"
    std::string time,date;                 // "HH:MM"; "YYYY-MM-DD" when it runs once
    std::vector<int> days;                 // 0 sunday .. 6 saturday when it runs every week
    int64_t next=0;                        // when it runs next (ms); 0: it ran once and is over
    int64_t warned=0;                      // the value of next the students were warned about
    int64_t last=0;                        // when it last ran or was missed; 0: never
    bool missed=false;                     // last: it was missed
    std::vector<ctl_res> res;              // last: what each computer said
  };
  std::vector<schedule> schedules() const;
  // id "" makes a new one (and sets id). "" when done, else "unknown", "bad" (a field is wrong),
  // "past" (that date and time is over), "unknown target" or "too many"
  std::string set_schedule(schedule&s);
  std::string drop_schedule(const std::string&id);   // "" or "unknown"

  // programs that may not run and websites that do not open, while the list is on (README
  // "Blocked programs", "Blocked websites")
  struct blocklist {
    std::string id,name,kind,target;       // "b1"; kind and target as in schedule
    std::vector<std::string> apps;         // as apps::norm() makes them
    bool on=true;
    std::vector<std::string> sites={};     // as sites::norm() makes them
  };
  std::vector<blocklist> blocklists() const;
  // id "" makes a new one (and sets id). "" when done, else "unknown", "no name", "too long",
  // "no apps", "unknown target", "too many", or "bad name" / "too wide" /
  // "system" / "bad site" / "site wide" (and bad: which)
  std::string set_blocklist(blocklist&b,std::string&bad);
  std::string drop_blocklist(const std::string&id);   // "" or "unknown"

  // focus mode (README "Focus mode"): what may be used while it is on; everything else is hidden
  // or does not open. apps empty: any program, sites empty: any website
  struct focus_list {
    std::string id,name,kind,target;       // "f1"; kind and target as in schedule
    std::vector<std::string> apps,sites;
    int mins=0;                            // for how long, 0: until it is ended
    int64_t until=0;                       // 0: off, FOREVER: until it is ended
    static constexpr int64_t FOREVER=INT64_MAX;
    static constexpr int MOST=12*60;
  };
  std::vector<focus_list> focus_lists() const;
  // as set_blocklist(); keeps "until" of one that is on
  std::string set_focus(focus_list&f,std::string&bad);
  std::string run_focus(const std::string&id,int mins,bool on,focus_list&f);   // "" or "unknown"
  std::string drop_focus(const std::string&id);
  // the website filter: a dns server on this computer. off until the teacher turns it on
  struct web_state {bool on=false,running=false; std::string ip,dns,err; std::vector<std::string> up; int64_t ca_since=0,ca_until=0;};   // dns: set by the teacher, "": automatic
  web_state web() const;
  std::string set_webca(bool on);            // a new key and certificate, or none. "" or why not
  std::string set_web(bool on,const std::string&dns);   // "" when saved, else "bad dns"; see web().err too

  // what happened to the computers, for the dashboard's bell (README "Timeline and
  // notifications"). kinds: see NOTE_KINDS in core.cpp. memory only; audit.log has all of it
  struct notice {uint64_t id=0; int64_t at=0; std::string kind,pc,what;};
  std::vector<notice> notices() const;       // oldest first
  std::map<std::string,bool> notify() const; // which kinds are on
  bool set_notify(const std::string&kind,bool on);   // false: no such kind

  // logins (false / "not started" before the first start())
  bool has_password() const;
  // of the first administrator. "" when set; else why ("too short", ...). who: for the audit log
  std::string set_password(const std::string&pw,const std::string&who);

private:
  void log(lvl l,const std::string&s);
  void hmsg(const std::string&ip,const std::string&id,const std::string&txt);
  // an agent connection: hello / join / auth / rekey, then metrics (see README)
  void agent_open(ix::WebSocket&ws,const std::string&ip);
  void agent_msg(ix::WebSocket&ws,const std::string&ip,const std::string&txt);
  void offer_rotation(ix::WebSocket&ws,const std::string&id);   // call without mu_
  // live screen viewing (guide section 4); all stream state below is guarded by mu_
  void agent_frame(ix::WebSocket&ws,const std::string&bin);
  int  may_watch(const std::string&id,bool&started);   // 200, 403, 404 or 429
  void send_stream(const std::string&id,bool on,int fps,int q,int w);  // call without mu_
  // tries: sign-in attempts on this connection; one that has not signed in after 10 s is closed
  struct prog {std::string sha,os,arch,why;};   // a program that can be updated. why: what is in the way
  struct conn {bool show=false,look=false,sw=false; std::string nonce,id,ip; bool authed=false,rekeying=false; int64_t opened=0; int tries=0; bool old=false,locks=false,blocks=false,helper=false; int files=0; bool fs=false,svc=false,docker=false,dmake=false,terms=false; prog self; std::string side; bool desk=false,poll=false,work=false,shot=false,periph=false,topo=false,ai=false,focus=false; int64_t ask_at=0; int asks=0; bool autostart=false;};   // locks: knows the classroom lock. helper: id is hp::key_id() of the computer's. files: 1 takes files, 2 too old for it. fs: has the file manager. svc: a helper that knows the services
  std::map<const void*,conn> conns_;  // agent connections, guarded by mu_
  std::unique_ptr<agent_keys> keys_;  // agents.json; has its own lock
  std::unique_ptr<auth> auth_;        // auth.json, sessions, audit.log; has its own lock
  ix::HttpResponsePtr http(ix::HttpRequestPtr rq,const std::string&ip,const auth::who*as=nullptr);   // as: who asks, when a key said so
  ix::HttpResponsePtr api_http(const ix::HttpRequestPtr&rq,const std::string&ip); api::keys api_keys_;
  void loop();

  mutable std::mutex mu_;
  std::map<std::string,mah> mah_;
  netif net_;
  std::unique_ptr<ix::WebSocketServer> wsr_;
  std::unique_ptr<ix::HttpServer> http_;
  tls_id tls_;                       // server.crt / server.key next to the executable
  std::string snap_,snap_t_;         // newest snapshot JSON, for GET /snapshot; snap_t_: for teachers. guarded by mu_
  std::vector<alert> alerts_;        // newest group alerts; guarded by mu_
  std::unique_ptr<history> hist_;  // has its own lock; never call it while holding mu_

  // names, descriptions, groups and removed computers, kept in machines.json next to the executable
  struct meta {std::string name,desc;};
  struct spec {std::string cpu_model; int16_t cores=0; uint64_t ram_tot_mb=0; bool remote=false,input=false,block=false,draw=false; std::string focus="old";};
  std::map<std::string,meta> meta_;  // guarded by mu_
  std::map<std::string,spec> specs_; // hardware identity; kept when a machine is forgotten
  std::set<std::string> removed_;    // guarded by mu_
  struct gone_pc {mah m; std::set<std::string> macs;};
  std::map<std::string,gone_pc> gone_;   // what was known of the removed ones; guarded by mu_
  std::vector<ban> bans_;                // guarded by mu_
  bool banned(const std::string&ip,const std::string&id,const std::string&mac);
  void wipe(const std::string&id);       // with mu_
  void seen_load(); void seen_save(); std::mutex seen_mu_; size_t seen_n_=0; int64_t started_=0;
  // newest screen frame per computer (memory only, never on disk), and who is being watched
  struct frame_t {std::string jpg; int64_t ts=0; uint16_t seq=0,w=0,h=0;};
  std::map<std::string,frame_t> frames_;
  std::map<std::string,int64_t> watch_;      // id -> lease end (steady clock, ms)
  // small previews on the dashboard's cards: all computers, while a dashboard shows its cards
  struct thumb_t {frame_t f; uint64_t ver=0; bool none=false;};   // none: the screen cannot be read now
  std::map<std::string,thumb_t> thumbs_;
  int64_t thumb_until_=0;                    // lease end (steady clock, ms); 0: off
  uint64_t thumb_ver_=0;
  int thumb_every_=0;                        // seconds between two pictures of one computer
  void thumb_tick(int tick);
  std::set<std::string> noview_;             // agents that refused with --no-view
  std::map<std::string,std::deque<std::pair<int64_t,size_t>>> frate_;  // (time, bytes) of the last second
  // host control, guarded by mu_: who refuses, the last command per computer (rate limit),
  // commands waiting for an answer (number -> id) and the answers that came
  struct ctl_ans {bool ok=false; std::string why,data;};
  std::set<std::string> noctl_;              // agents that refused with --no-control
  std::map<std::string,int64_t> ctl_last_;   // "<id> message" / "<id> lock" -> when
  std::map<uint64_t,std::string> ctl_wait_;
  std::map<uint64_t,ctl_ans> ctl_ans_;
  uint64_t ctl_n_=0;
  std::condition_variable ctl_cv_;
  // classroom lock: true locked, false to be unlocked as soon as it is back; no entry: not
  // locked. kept in memory; after a server restart the agents tell which ones still are
  std::map<std::string,bool> lock_;
  std::map<std::string,std::string> lock_text_;   // the message on it; only counts while lock_ is true
  void sync_lock(ix::WebSocket&ws,const std::string&id,bool is,bool tell,const std::string&text={});   // call without mu_
  std::vector<pc_group> groups_;             // guarded by mu_, saved in machines.json
  std::vector<schedule> sched_;              // guarded by mu_, saved in machines.json
  std::thread sched_th_;                     // its own thread: control() waits for the computers
  void sched_loop();
  void sched_run(const schedule&s);          // call these two without mu_
  std::vector<std::string> own_out(const schedule&s,std::vector<std::string>&ids) const;
  void sched_tell(const schedule&s,bool off);   // the warning, or (off) that it was called off
  std::vector<blocklist> blocks_;            // guarded by mu_, saved in machines.json
  struct hit_t {std::string app,why; int64_t at=0,since=0; int n=0; bool site=false;};   // n: told since then, for the limit
  std::map<std::string,hit_t> hits_;         // guarded by mu_, memory only
  // tells the agents what is blocked there: all of them, or only id. call without mu_
  void push_blocks(const std::string&id="");
  std::vector<focus_list> focus_;            // guarded by mu_, saved in machines.json
  // what is on for a computer, put together from its lists. with mu_. own: the server's computer
  struct focus_now {bool on=false,by_app=false,by_site=false; std::set<std::string> apps,sites; int64_t until=0;};
  focus_now focus_for(const std::vector<std::string>&ids,bool own) const;
  void push_focus(const std::string&id="");
  // setting windows computers up for the website filter: their agent does it when it may
  struct webset {std::string why,failed; bool on=false,guard=false,has=false,tried=false; int64_t since=0;};   // since: it is at work
  std::map<std::string,webset> websets_;     // guarded by mu_, memory only
  void web_head(const std::string&id,const nlohmann::json&j);
  // tells the agents to begin. ids: these, or all that need it when empty. returns how many. without mu_
  int push_webset(const std::vector<std::string>&ids,bool again,bool retry=false);
  // agents that start by themselves (README "Starting by itself")
  std::atomic<bool> autostart_{true};        // saved
  struct starter {bool old=false,on=false; std::string why;};
  std::map<std::string,starter> starts_;     // guarded by mu_, memory only: what the agents said
  void push_autostart(const std::string&only);   // "": to all. call without mu_
  std::mutex push_mu_;
  outbox out_;                               // files for the computers; has its own lock
  void push_files(const std::vector<std::string>&ids);   // tells their agents which files wait for them. call without mu_
  void file_ended(const std::string&id,bool full,const std::string&f,const std::string&why);
  void file_result(const outbox::file&f);    // for the log, when the last computer is done
  // student messages (README): what students write, their files and raised hands
  chat chat_;                                // its own lock
  polls polls_;                              // its own lock
  lessons lessons_;                          // its own lock
  void lesson_tick(const std::map<std::string,bool>&up);   // without mu_
  void lesson_end(const std::string&by);
  bool in_poll(const question&p,const std::string&id) const {return in_to(p.kind,p.target,id);}   // with mu_
  bool in_to(const std::string&kind,const std::string&target,const std::string&id) const;         // the same
  cases help_{"wait",{"wait","assigned","helping","done","gone"}};      // raised hands; its own lock
  cases inc_{"open",{"open","ack","work","done"}};                      // incidents; its own lock
  void help_end(const std::string&pc,const std::string&by,const char*st);    // "": all of them. the hands go down. without mu_
  shots shots_;                              // its own lock
  void shot_ask();                           // asks the next computers. without mu_
  // the computers of a request: "id" or "pc", "ids", "group" or "all". 0, or the status to answer with. without mu_
  int pick_some(const nlohmann::json&j,std::vector<std::string>&ids,std::string&to) const;
  works works_;                              // assignments; its own lock
  std::map<std::string,int64_t> work_log_;   // "<user> <assignment>" -> its files were downloaded, last logged. guarded by mu_
  nlohmann::json work_json(const works::work&w,bool all);    // for the dashboard. without mu_
  std::vector<std::string> work_missing(const works::work&w) const;    // the computers without a file. without mu_
  void work_msg(ix::WebSocket&ws,const nlohmann::json&j);
  nlohmann::json poll_json(const question&p);    // for the dashboard. without mu_
  void poll_vote(ix::WebSocket&ws,const nlohmann::json&j);
  bool chat_on_=false;                       // guarded by mu_, saved
  void push_desk(const std::string&only);    // tells the agents what their page shows; "": all. these without mu_
  void chat_msg(ix::WebSocket&ws,const std::string&ip,const std::string&type,const nlohmann::json&j);
  void chat_piece(ix::WebSocket&ws,const std::string&bin);
  // updates (README): a newer agent or helper for a computer
  struct upd_job {
    int st=0;                                // 0 waits, 1 loads, 2 starts again, 3 done, 4 failed
    std::string kind,sha,why,by; updates::build b;
    bool side=false;                         // the agent, through the helper beside it
    const void*ws=nullptr; uint64_t at=0; int64_t last=0;
  };
  updates ups_;                              // the programs; its own lock
  std::map<std::pair<std::string,std::string>,upd_job> upd_;   // computer id, "agent" or "helper"; guarded by mu_
  void upd_tick();                           // these without mu_
  void upd_msg(ix::WebSocket&ws,const std::string&type,const nlohmann::json&j);
  void upd_head(ix::WebSocket&ws,const nlohmann::json&j);       // an agent or a helper said what it is
  void upd_end(const std::string&pc,const upd_job&x);
  ix::HttpResponsePtr upd_http(const std::string&u,bool post,const ix::HttpRequestPtr&rq,const nlohmann::json&j,const std::string&ip,const std::string&by,const std::string&name,
    const std::function<ix::HttpResponsePtr(int,const char*,const nlohmann::json&)>&reply);
  // file manager (README): asks the agent, or with full the helper, and waits for the answer.
  // st as in ctl_res. raw: a piece of a file instead of json. call without mu_
  struct fs_ans {int st=0; std::string why,data; bool raw=false;};
  fs_ans fs_ask(const std::string&id,bool full,nlohmann::json m,int wait_ms);
  void fs_came(const ix::WebSocket&ws,uint64_t n,fs_ans a);
  struct fs_wait {const void*ws=nullptr; bool done=false; fs_ans a;};
  std::map<std::string,int64_t> looked_;    // guarded by mu_: who looked at what of docker, for one line in the log and not one for each refresh
  std::map<uint64_t,fs_wait> fs_wait_;       // guarded by mu_; numbers from ctl_n_
  std::condition_variable fs_cv_;
  std::deque<notice> notes_;                 // guarded by mu_, the newest 50
  uint64_t note_n_=0;
  std::map<std::string,bool> notify_;        // guarded by mu_, only what was changed; saved in machines.json
  std::map<std::string,int64_t> crash_;      // computer id -> the last crash told; guarded by mu_, saved too
  struct pc_state {int seen=0; int64_t ending=0,since=0; int n=0; bool low=false;};   // seen: 1 online, 2 not
  std::map<std::string,pc_state> pcs_;       // guarded by mu_
  void note(const std::string&kind,const std::string&pc,const std::string&what);   // call these three without mu_
  void happened(const std::string&kind,const std::string&pc,const std::string&ip,const std::string&what);
  void pc_event(const std::string&id,const std::string&ip,const std::string&kind,std::string what,int64_t at);
  void watch_pcs(const std::vector<mah>&now,int64_t n);
  struct lost_pc {std::string id,ip; int64_t at=0;};
  std::vector<lost_pc> lost_; int64_t lost_new_=0;       // gone just now, for "at the same time"; watch_pcs only
  void lost_tick(const std::vector<mah>&now,int64_t n);
  struct bad_times {std::deque<int64_t> sys,app;};
  std::map<std::string,bad_times> bad_;                  // crashes of the last 30 days; guarded by mu_
  void load_crashes();
  inventory inv_;                            // its own lock
  std::map<std::string,int64_t> inv_ask_;    // when a computer was last asked by itself; guarded by mu_
  monitor mon_; void mon_tick();
  trends trend_; aiuse ai_; std::map<std::string,int64_t> ai_ask_; void ai_tick();
  notifier note_; std::map<std::string,int64_t> crit_;    // crit_: since when a computer is critical; only the tick uses it
  void tell(const cases::item&i);                        // an incident, to the people outside
  comply comply_; wear wear_; topo topo_;                // their own locks
  nlohmann::json comply_json();              // every rule and which computers do not meet it. without mu_
  std::set<std::string> inv_now_;            // asked for by a person; guarded by mu_
  dockjobs dock_; void dock_tick(); void dock_ended(const dockjobs::end&e);
  software sw_;
  void sw_tick(); void sw_ended(const software::end&e);
  std::map<std::string,int64_t> topo_ask_;   // when a computer was last asked for its place in the network; 0: ask now
  void topo_tick();                          // every half hour, some a second
  void inv_tick();                           // asks for inventories that are missing or a day old, one a second
  // website filter. never take web_mu_ while holding mu_: stopping the filter waits for its
  // threads, and they take mu_
  mutable std::mutex web_mu_;
  webfilter web_;                            // guarded by web_mu_
  std::string web_err_;                      // guarded by web_mu_: why it does not run
  std::shared_ptr<webca> ca_;                // guarded by web_mu_
  struct ca_at {std::string fp; bool ff=false; int64_t at=0;};
  std::map<std::string,ca_at> ca_seen_;      // address -> what its guard says it has; guarded by mu_
  std::string ca_fp_;                        // guarded by mu_: the current one, "" when off
  bool web_on_=false; std::string web_dns_;  // guarded by mu_, saved in machines.json
  std::map<std::string,std::string> addr_;   // computer id -> its last address; guarded by mu_, saved in machines.json
  std::map<std::string,std::vector<std::string>> macs_;   // computer id -> hardware addresses, the last one used first, at most 4; guarded by mu_, saved too
  std::vector<std::string> asleep() const;   // ids that could be woken: not online, also those not seen since the start
  bool addr_new_=false;                      // guarded by mu_: to be saved
  std::map<std::string,int64_t> web_seen_;   // address -> its last lookup; guarded by mu_
  struct web_hit {std::string id,ip,site;};
  std::vector<web_hit> web_hits_;            // guarded by mu_: to be logged and told by web_loop()
  std::map<std::string,int64_t> web_told_;   // "<id or address> <site>" -> when; guarded by mu_
  void web_apply();                          // starts or stops it as set. call without mu_
  bool web_blocked(const std::string&ip,const std::string&name);
  std::vector<std::string> ids_at(const std::string&ip) const;   // call these two with mu_
  bool sites_on(const blocklist&b,const std::vector<std::string>&ids,bool own) const;
  std::set<std::string> web_list(const std::string&ip,bool&focus,std::set<std::string>&only) const;    // blocked for that address; focus: only these open
  void web_loop();
  std::thread web_th_;
  // the computers of a target (kind as in schedule) and its name for the log; false: no such group
  // the computers of a group or all of them. without those under maintenance, unless whole
  bool pick(const std::string&kind,const std::string&target,std::vector<std::string>&ids,std::string&who,bool whole=false) const;
  // what the teacher turned off on a computer. *_did: the agent or the helper has done it and has to be told when it is over
  struct dev_t {bool mic=true,cam=true,usb=true,a_did=false,h_did=false; nlohmann::json a,h;};      // a, h: what they said last, not saved
  std::map<std::string,dev_t> dev_;          // guarded by mu_, in machines.json
  void dev_push(const std::string&pc);       // tells the agent and the helper. without mu_
  void dev_said(const std::string&pc,bool helper,const nlohmann::json&j);
  nlohmann::json dev_json(const std::string&pc) const;      // with mu_
  struct maint_t {std::string text,by; int64_t at=0;};
  std::map<std::string,maint_t> maint_;      // guarded by mu_, like the next two; all in machines.json
  // set once, run with one click (README "Bookmarks")
  struct bookmark {std::string id,name,kind,what; bool teach=false;};     // kind: "app", "site" or "cmd". teach: teachers may run it
  std::vector<bookmark> marks_;
  // what a class needs, turned on together with its session (README "Class templates")
  struct class_tpl {std::string id,name,kind,target,focus,text; std::vector<std::string> lists,marks; bool chat=false;};
  std::vector<class_tpl> tpls_;
  static nlohmann::json tpl_json(const class_tpl&t);
  void load_tools(const nlohmann::json&j);   // both and maint_, with mu_
  void set_chat(bool on);
  nlohmann::json run_bookmark(const bookmark&b,const std::vector<std::string>&ids,const std::string&to,const std::string&by);   // {done,failed}
  void tpl_start(const class_tpl&t,const std::string&by,int role);
  void tpl_undo(const nlohmann::json&u);
  int send_to(const std::string&id,const std::string&msg);   // signed-in connections reached; call without mu_
  // full-resolution view (README): one viewer per computer, a websocket on the dashboard's
  // port. the server passes h.264 frames on and keeps none of them
  struct rview {std::shared_ptr<ix::WebSocket> view,agent; std::string ip,token; int64_t since=0; uint64_t bytes=0; bool ctl=false,drew=false; int64_t ctl_since=0;};
  std::map<std::string,rview> remote_;       // computer id -> its viewer; guarded by mu_
  void view_open(const std::shared_ptr<ix::WebSocket>&ws,const std::string&ip,const std::string&uri,const std::string&cookie,const std::string&origin,const std::string&host);
  void view_msg(ix::WebSocket&ws,const std::string&txt);
  void view_end(const std::string&id,const ix::WebSocket*view,int code,const std::string&why);  // view: only if it is this one (nullptr: any)
  void remote_frame(ix::WebSocket&ws,const std::string&bin);
  // remote terminal (README): a websocket on the dashboard's port, passed on to the helper of
  // that computer. administrators only. what is typed and printed is never kept
  struct rterm {std::shared_ptr<ix::WebSocket> view,helper; std::string pc,by,token,account,user; int64_t since=0; bool asked=false,keep=false;};   // keep: its helper lets it go on without a browser.   // asked: an account was chosen
  std::map<std::string,rterm> terms_;        // by the terminal's id; guarded by mu_
  std::map<std::string,std::shared_ptr<ix::WebSocket>> helpers();   // computer id -> its helper. call without mu_
  void term_open(const std::shared_ptr<ix::WebSocket>&ws,const std::string&ip,const std::string&uri,const std::string&cookie,const std::string&origin,const std::string&host);
  void term_msg(const ix::WebSocket&ws,const std::string&data,bool binary);
  void term_end(const std::string&t,int code,const std::string&why);
  void helper_msg(ix::WebSocket&ws,const std::string&ip,const std::string&id,const std::string&type,const std::string&txt);
  void helper_out(const ix::WebSocket&ws,const std::string&bin);
  // the teacher's screen in a window on the students' computers (share.cpp)
  struct rshare {
    struct pc {std::weak_ptr<ix::WebSocket> ws; std::string st,why; int64_t at=0; uint32_t sent=0; bool busy=false;};   // st: wait on closed fail old busy off self
    std::shared_ptr<ix::WebSocket> view; std::string by,ip,token,kind,target,who; int64_t since=0,t0=0;   // since 0: not begun
    std::shared_ptr<const std::string> pic; uint32_t seq=0;
    std::map<std::string,pc> pcs;
  };
  std::map<int,rshare> shares_; int share_n_=0;   // guarded by mu_. call the others without it
  void share_open(const std::shared_ptr<ix::WebSocket>&ws,const std::string&ip,const std::string&token,const std::string&origin,const std::string&host);
  void share_msg(const ix::WebSocket&ws,const std::string&data,bool binary);
  void share_agent(const ix::WebSocket&ws,const std::string&pc,const nlohmann::json&j);
  void share_tick(); void share_pump(int id); void share_end(int id,int code,const std::string&why);
  nlohmann::json share_json() const;
  bool meta_loaded_=false;
  std::mutex io_;                    // serializes writes of machines.json
  void load_meta();
  void save_meta();                  // takes mu_ itself; never call while holding it
  std::thread th_;
  std::atomic<bool> run_{false};
};
