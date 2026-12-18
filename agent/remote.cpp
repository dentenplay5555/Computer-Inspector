#include "remote.hpp"
#include "desk.hpp"
#include "video.hpp"
#include "common/remote_proto.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>

using nlohmann::json;

static int64_t now_us() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

bool Remote::supported() {static const bool ok=make_video_source()!=nullptr; return ok;}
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
  cv_.notify_all();
}

void Remote::state(const char* s,const std::string& why) {
  json j={{"type","remote_state"},{"state",s}};
  if (!why.empty()) j["why"]=why;
  text_(j.dump(-1,' ',false,json::error_handler_t::replace));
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
    else if (type=="remote_ack") {
      if (!j.contains("seq")||!j["seq"].is_number_unsigned()) return;
      uint64_t n=j["seq"].get<uint64_t>();
      int64_t t=now_us();
      std::lock_guard<std::mutex> lock(mu_);
      while (!sent_.empty()&&sent_.front().seq<=n) {
        if (sent_.front().seq==n) {
          double d=(double)(t-sent_.front().at)/1000.0;
          delay_=delay_>0?delay_*0.8+d*0.2:d;
        }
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
    desk_banner("ครูกำลังดูหน้าจอนี้ / Your teacher is viewing this screen");
    try {session();} catch (const std::exception& e) {state("failed",e.what()); off();}
    if (!on_||!run_) {
      desk_banner("");
      std::fprintf(stderr,"[remote] teacher stopped viewing\n");
    }
  }
  desk_banner("");
}

void Remote::session() {
  const int64_t gen=gen_;
  const int fps=fps_,kmax=kbps_;
  int kbps=kmax;
  auto src=make_video_source();
  std::string why;
  if (!src->open(fps,kbps,why)) {
    std::fprintf(stderr,"[remote] cannot start: %s\n",why.c_str());
    state("failed",why);
    off();
    return;
  }
  std::fprintf(stderr,"[remote] %dx%d, %s\n",src->width(),src->height(),src->name().c_str());
  {std::lock_guard<std::mutex> lock(mu_); sent_.clear(); delay_=0;}
  state("on",src->name());
  want_key_=false;
  // at most a quarter of a second of frames on the way (3 at least): this bounds the delay
  const size_t ahead=(size_t)std::max(3,fps/4);
  const int64_t gap=1000000/fps;
  int64_t due=now_us(),stat_at=due+1000000,calm=due,enc_us=0;
  size_t bytes=0;
  int frames=0,held=0;
  bool paused=false;
  std::string data;
  while (live(gen)) {
    {
      std::unique_lock<std::mutex> lock(mu_);
      if (sent_.size()>=ahead) {
        held++;
        cv_.wait_for(lock,std::chrono::milliseconds(200),[&]{return sent_.size()<ahead||!live(gen);});
        // nothing confirmed for 5 s: the browser may have dropped them; begin again with a key frame
        if (sent_.size()>=ahead&&now_us()-sent_.back().at>5000000) {sent_.clear(); want_key_=true;}
      }
    }
    if (!live(gen)) break;
    int64_t t=now_us();
    if (t<due) std::this_thread::sleep_for(std::chrono::microseconds(due-t));
    if (want_key_.exchange(false)) src->force_key();
    bool full;
    {std::lock_guard<std::mutex> lock(mu_); full=sent_.size()>=ahead;}
    if (!full) {
      int64_t at=now_us();
      bool key=false;
      auto r=src->next(15,data,key);
      if (r==video_source::got::unavailable) {
        if (!paused) {paused=true; state("paused");}
        src->force_key();
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait_for(lock,std::chrono::milliseconds(500),[&]{return !live(gen);});
      } else if (r==video_source::got::frame&&data.size()<=rp::MAX_FRAME) {
        if (paused) {paused=false; state("on",src->name());}
        int64_t end=now_us();
        due=std::max(due+gap,end-gap);
        {std::lock_guard<std::mutex> lock(mu_); sent_.push_back({++seq_,at});}
        bin_(rp::pack(key,(uint16_t)src->width(),(uint16_t)src->height(),seq_,data));
        frames++; bytes+=data.size(); enc_us+=end-at;
      }
    }
    t=now_us();
    if (t>=stat_at) {
      double d;
      {std::lock_guard<std::mutex> lock(mu_); d=delay_;}
      // quality follows the delay: down at once, up slowly after 3 calm seconds
      int want=kbps;
      if (held>2||d>250) {want=std::max(rp::KBPS_MIN,kbps*7/10); calm=t;}
      else if (d>120) calm=t;
      else if (t-calm>3000000&&kbps<kmax) want=std::min(kmax,kbps*12/10+100);
      if (want!=kbps) {kbps=want; src->set_kbps(kbps);}
      json j={{"type","remote_state"},{"state","stat"},{"fps",frames},{"kbps",(int)(bytes*8/1000)},
        {"limit",kbps},{"delay",(int)d},{"enc",frames?(int)(enc_us/frames/1000):0}};
      text_(j.dump());
      frames=0; bytes=0; held=0; enc_us=0; stat_at=t+1000000;
    }
  }
}
