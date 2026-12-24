#include "remote.hpp"
#include "desk.hpp"
#include "input.hpp"
#include "lock.hpp"
#include "draw.hpp"
#include "screens.hpp"
#include "video.hpp"
#include "common/remote_proto.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>

using nlohmann::json;

static const char* const VIEWING="คุณครูกำลังรับชมหน้าจอนี้ / Your teacher is viewing this screen";

static int64_t now_us() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

bool Remote::supported() {static const bool ok=make_video_source()!=nullptr; return ok;}
bool Remote::can_control() {return supported()&&input_supported();}
void Remote::start() {
  if (!supported()||run_.exchange(true)) return;
  th_=std::thread([this]{loop();});
}
void Remote::stop() {
  off();
  run_=false;
  cv_.notify_all();
  if (th_.joinable()) th_.join();
}
void Remote::off() {
  on_=false;
  draw_off();                                // the lines go with the view
  control(false);
  cv_.notify_all();
}

void Remote::state(const char* s,const std::string& why) {
  json j={{"type","remote_state"},{"state",s}};
  if (!why.empty()) j["why"]=why;
  text_(j.dump(-1,' ',false,json::error_handler_t::replace));
}

static json screens_json(std::string& now) {
  const auto v=list_screens();
  const screen_info* p=pick_screen(v);
  now=p?p->id:std::string();
  json a=json::array();
  for (size_t i=0;i<v.size()&&i<rp::MAX_SCREENS;i++) a.push_back({{"id",v[i].id},{"w",v[i].w},{"h",v[i].h},{"main",v[i].main}});
  return a;
}
void Remote::screens_state(const char* s,const std::string& why) {
  std::string now;
  json j={{"type","remote_state"},{"state",s},{"screens",screens_json(now)}};
  j["screen"]=now;
  shown_=j["screens"].dump(-1,' ',false,json::error_handler_t::replace)+now;
  if (!why.empty()) j["why"]=why;
  text_(j.dump(-1,' ',false,json::error_handler_t::replace));
}

// on: the teacher's mouse and keyboard work here. off always lets go of what they held
void Remote::control(bool on) {
  ctl_=on;
  lock_teacher(on);                          // on a locked computer too
  if (!on) input_release();
}
void Remote::input(const json& e) {
  if (!e.is_array()||e.empty()||!e[0].is_string()) return;
  int v[2]={0,0};
  for (size_t i=1;i<e.size()&&i<3;i++) {
    if (!e[i].is_number_integer()) return;
    v[i-1]=(int)std::clamp<int64_t>(e[i].get<int64_t>(),-65535,65535);
  }
  const std::string k=e[0].get<std::string>();
  if (k=="r") input_release();
  else if (e.size()!=3) return;
  else if (k=="m") input_move(std::clamp(v[0],0,65535),std::clamp(v[1],0,65535));
  else if (k=="b") input_button(v[0],v[1]!=0);
  else if (k=="w") input_wheel(std::clamp(v[0],-1200,1200),std::clamp(v[1],-1200,1200));
  else if (k=="k") input_key(v[0],v[1]!=0);
}

// the teacher draws on this screen: the first line opens the window on the monitor being viewed
void Remote::draw(const json& j) {
  if (!on_||no_input||!j.contains("op")||!j["op"].is_string()) return;
  const std::string op=j["op"].get<std::string>();
  auto num=[&](const json& v,int hi){return v.is_number_integer()?(int)std::clamp<int64_t>(v.get<int64_t>(),0,hi):-1;};
  const int id=j.contains("id")?num(j["id"],1<<30):-1;
  std::string line;
  if (op=="c") line="c";
  else if (id<0) return;
  else if (op=="u") line="u "+std::to_string(id);
  else if (op=="s") {
    const std::string c=j.contains("c")&&j["c"].is_string()?j["c"].get<std::string>():"";
    const int w=j.contains("w")?num(j["w"],100):-1;
    if (c.size()!=6||c.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos||w<1) return;
    line="s "+std::to_string(id)+" "+c+" "+std::to_string(w);
    if (!draw_is_on()) {
      const auto v=list_screens();
      const screen_info* s=pick_screen(v);
      const std::string why=s?draw_on(*s):"no monitor";
      if (!why.empty()) {
        std::fprintf(stderr,"[remote] cannot draw: %s\n",why.c_str());
        state("draw",why);
        return;
      }
    }
  } else if (op=="p") {
    if (!j.contains("p")||!j["p"].is_array()||j["p"].size()%2||j["p"].size()>1024) return;
    line="p "+std::to_string(id);
    for (const auto& v:j["p"]) {
      const int n=num(v,10000);
      if (n<0) return;
      line+=" "+std::to_string(n);
    }
  } else return;
  draw_line(line);
}

// every field is checked; nothing may be thrown into the websocket callback
void Remote::handle(const std::string& type,const json& j) {
  try {
    if (type=="remote") {
      if (!j.contains("on")||!j["on"].is_boolean()) return;
      if (!j["on"].get<bool>()) {off(); return;}
      if (disabled) {state("refused"); return;}
      if (!supported()) {state("failed","this system is not supported yet"); return;}
      auto num=[&](const char* k,int lo,int hi,int def) {
        return j.contains(k)&&j[k].is_number_unsigned()?(int)std::clamp<uint64_t>(j[k].get<uint64_t>(),(uint64_t)lo,(uint64_t)hi):def;
      };
      fps_=num("fps",rp::FPS_MIN,rp::FPS_MAX,rp::FPS_DEF);
      kbps_=num("kbps",rp::KBPS_MIN,rp::KBPS_MAX,rp::KBPS_DEF);
      gen_++;
      on_=true;
      cv_.notify_all();
    } else if (type=="remote_key") want_key_=true;
    else if (type=="remote_screen") {
      if (!on_||!j.contains("id")||!j["id"].is_string()) return;
      choose_screen(j["id"].get<std::string>());
      draw_off();                            // they were drawn for the other one
      input_release();                       // nothing stays held on the old one; the next move is on the new one
      switch_=true;
    }
    else if (type=="remote_ctl") {
      if (!j.contains("on")||!j["on"].is_boolean()||!on_) return;
      const bool on=j["on"].get<bool>();
      const char* no=!on?"":!can_control()?"unsupported":no_input?"no-control":!input_allowed()?"permission":"";
      control(on&&!*no);
      json a={{"type","remote_state"},{"state","control"},{"on",ctl_.load()}};
      if (*no) a["why"]=no;
      text_(a.dump());
    } else if (type=="remote_in") {
      if (!ctl_||!on_||paused_||!j.contains("e")||!j["e"].is_array()||j["e"].size()>(size_t)rp::MAX_EVENTS) return;
      for (const auto& e:j["e"]) input(e);
    }
    else if (type=="remote_draw") draw(j);
    else if (type=="remote_ack") {
      if (!j.contains("seq")||!j["seq"].is_number_unsigned()) return;
      uint64_t n=j["seq"].get<uint64_t>();
      int64_t t=now_us();
      std::lock_guard<std::mutex> lock(mu_);
      while (!sent_.empty()&&sent_.front().seq<=n) {
        double d=(double)(t-sent_.front().at)/1000.0;
        seen_.min=seen_.count?std::min(seen_.min,d):d;
        seen_.sum+=d; seen_.count++;
        sent_.pop_front();
      }
      cv_.notify_all();
    }
  } catch (...) {}
}

void Remote::loop() {
  while (run_) {
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_.wait_for(lock,std::chrono::milliseconds(500),[&]{return on_||!run_;});
    }
    if (!run_||!on_) continue;
    std::fprintf(stderr,"[remote] *** teacher is viewing this screen in full quality ***\n");
    desk_banner(VIEWING);
    try {session();} catch (const std::exception& e) {state("failed",e.what()); off();}
    if (!on_||!run_) {
      desk_banner("");
      std::fprintf(stderr,"[remote] teacher stopped viewing\n");
    }
  }
  desk_banner("");
}

// pacing: a steady 60 pictures a second while this computer and the network keep up, else a
// steady half of that. a rate in between, or one that keeps changing, looks like stutter.
// a still screen is sent 30 times a second too, so the view never falls asleep (cheap: such a
// frame is a few hundred bytes)
void Remote::session() {
  const int64_t gen=gen_;
  const int fps=fps_,kmax=kbps_;
  int kbps=std::min(kmax,15000);
  std::unique_ptr<video_source> src;
  std::string why;
  choose_screen("");                         // every view begins with the main one
  switch_=false;
  auto begin=[&]{
    src.reset();                             // first let go of the old one
    src=make_video_source();
    return src&&src->open(fps,kbps,why);
  };
  if (!begin()) {
    std::fprintf(stderr,"[remote] cannot start: %s\n",why.c_str());
    state("failed",why);
    off();
    return;
  }
  std::fprintf(stderr,"[remote] %dx%d, %s\n",src->width(),src->height(),src->name().c_str());
  {std::lock_guard<std::mutex> lock(mu_); sent_.clear(); seen_=seen_t{};}
  screens_state("on",src->name());
  want_key_=false;
  paused_=false;
  bool told=false;                           // the banner says "controlling"

  bool half=false,paused=false;
  int rate=fps,slow=0;                       // slow: checks in a row where the work took too long
  int64_t due=now_us(),last_sent=0,ctl_at=due+250000,stat_at=due+1000000;
  int64_t calm=due,up_at=due,cut_at=0,fast_at=due,back_off=3000000;    // when things were last bad, raised, may speed up
  double base=0;                             // the shortest delay seen lately: what is above it is waiting in line
  struct {size_t bytes=0; int frames=0,held=0; int64_t cap=0,conv=0,enc=0;} c,a;   // per 250 ms, per second
  double stat_delay=0; int stat_acks=0;
  std::string data;
  while (live(gen)) {
    int64_t t=now_us();
    if (t<due) {std::this_thread::sleep_for(std::chrono::microseconds(due-t)); continue;}
    const int64_t gap=1000000/rate;
    due+=gap;
    if (due<t) due=t+gap;                    // too late to catch up: start a new beat

    // frames on the way: at most 150 ms of them (4 at least). this bounds the delay
    const size_t ahead=(size_t)std::max(4,rate*150/1000);
    bool full=false;
    {
      std::unique_lock<std::mutex> lock(mu_);
      if (sent_.size()>=ahead) {
        c.held++;
        cv_.wait_for(lock,std::chrono::milliseconds(50),[&]{return sent_.size()<ahead||!live(gen);});
        full=sent_.size()>=ahead;
        // the browser is gone or stuck: do not leave a key or button held down
        if (full&&ctl_&&now_us()-sent_.front().at>2000000) input_release();
        // nothing confirmed for 5 s: the browser may have dropped them; begin again with a key frame
        if (full&&now_us()-sent_.back().at>5000000) {sent_.clear(); want_key_=true; full=false;}
      }
    }
    if (!live(gen)) break;
    if (ctl_!=told) {
      told=!told;
      desk_banner(told?"คุณครูกำลังควบคุมเครื่องนี้ / Your teacher is controlling this computer":VIEWING);
      std::fprintf(stderr,"[remote] teacher %s\n",told?"controls the mouse and keyboard":"stopped controlling");
    }
    if (switch_.exchange(false)) {
      bool ok=begin();
      if (!ok) {choose_screen(""); ok=begin();}        // that one cannot be read: back to the main one
      if (!ok) {
        std::fprintf(stderr,"[remote] cannot switch: %s\n",why.c_str());
        state("failed",why);
        off();
        return;
      }
      std::fprintf(stderr,"[remote] now %dx%d, %s\n",src->width(),src->height(),src->name().c_str());
      paused=paused_=false;
      screens_state("on",src->name());
      due=now_us();
    }
    if (!full) {
      if (want_key_.exchange(false)) src->force_key();
      const int64_t at=now_us();
      bool key=false;
      auto r=src->next(at-last_sent>=1000000/30-3000,data,key);
      if (r==video_source::got::unavailable) {
        if (!paused) {paused=paused_=true; input_release(); state("paused");}
        src->force_key();
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait_for(lock,std::chrono::milliseconds(300),[&]{return !live(gen);});
      } else if (r==video_source::got::none) {
        due=at+2000;                         // look again soon: this way the beat follows the display's
      } else if (r==video_source::got::frame&&data.size()<=rp::MAX_FRAME) {
        if (paused) {paused=paused_=false; screens_state("on",src->name());}
        {std::lock_guard<std::mutex> lock(mu_); sent_.push_back({++seq_,at});}
        bin_(rp::pack(key,(uint16_t)src->width(),(uint16_t)src->height(),seq_,data));
        last_sent=at;
        c.frames++; c.bytes+=data.size();
        c.cap+=src->last.cap; c.conv+=src->last.conv; c.enc+=src->last.enc;
      }
    }

    t=now_us();
    if (t<ctl_at) continue;
    const double secs=(double)(t-ctl_at+250000)/1e6;
    ctl_at=t+250000;
    seen_t n;
    {std::lock_guard<std::mutex> lock(mu_); n=seen_; seen_=seen_t{};}
    const double d=n.count?n.sum/n.count:0;
    if (n.count) base=base>0?std::min(base+0.5,n.min):n.min;
    const double line=n.count?d-base:0;      // ms spent waiting in line
    const int used=(int)((double)c.bytes*8/1000/secs);
    const bool bad=c.held>0||line>50;
    if (bad) calm=t;
    int want=kbps;
    // congested by what is sent here (a hiccup of the network itself is no reason for a worse picture)
    if (bad&&used>3000&&t>cut_at+700000) {cut_at=t; want=std::max(rp::KBPS_MIN,std::min(kbps,std::max(used,3000))*3/4);}   // then see if it helped
    else if (t-calm>1500000&&t-up_at>500000&&used>kbps/2&&kbps<kmax) {want=std::min(kmax,kbps*23/20); up_at=t;}
    if (want!=kbps) {kbps=want; src->set_kbps(kbps);}
    a.bytes+=c.bytes; a.frames+=c.frames; a.held+=c.held; a.cap+=c.cap; a.conv+=c.conv; a.enc+=c.enc;
    stat_delay+=n.sum; stat_acks+=n.count;
    // between full and half rate
    const int64_t work=c.frames?(c.cap+c.conv+c.enc)/c.frames:0;
    slow=c.frames>3&&work>1000000/fps*92/100?slow+1:0;
    if (!half&&(slow>=3||(bad&&kbps<8000))) {
      half=true; fast_at=t+back_off; back_off=std::min<int64_t>(back_off*2,60000000);
    } else if (half&&t>fast_at&&t-calm>3000000&&c.frames&&work<1000000/fps*80/100&&(kbps>=8000||used<kbps/2)) half=false;
    rate=half?std::max(fps/2,rp::FPS_MIN):fps;
    c={};
    if (t>=stat_at) {
      const int f=std::max(1,a.frames);
      const double sec=(double)(t-stat_at+1000000)/1e6;
      stat_at=t+1000000;
      json j={{"type","remote_state"},{"state","stat"},{"fps",(int)(a.frames/sec+0.5)},{"kbps",(int)((double)a.bytes*8/1000/sec)},
        {"limit",kbps},{"delay",stat_acks?(int)(stat_delay/stat_acks):0},{"held",a.held},
        {"cap",(int)(a.cap/f/100)},{"conv",(int)(a.conv/f/100)},{"enc",(int)(a.enc/f/100)}};   // 0.1 ms each
      text_(j.dump());
      std::string now;                       // plugged in or out meanwhile?
      const json scr=screens_json(now);
      if (!switch_&&scr.dump(-1,' ',false,json::error_handler_t::replace)+now!=shown_) screens_state("screens");
      a={}; stat_delay=0; stat_acks=0;
    }
  }
}
