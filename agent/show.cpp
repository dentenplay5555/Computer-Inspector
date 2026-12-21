#include "show.hpp"
#include "../common/show_proto.hpp"
#include <chrono>

const char*const SHOW_TITLE="หน้าจอของคุณครู / Teacher's screen";
const char*const SHOW_ASK="ต้องการปิดหน้าจอของคุณครูหรือไม่\nDo you want to close the teacher's screen?";
const char*const SHOW_MORE="คุณครูจะได้รับแจ้งว่าหน้าต่างนี้ถูกปิด\nThe teacher will be informed that this window was closed.";
const char*const SHOW_YES="ปิดหน้าต่าง / Close";
const char*const SHOW_NOT="ดูต่อ / Keep watching";

using nlohmann::json;
Show::Show(std::function<void(const std::string&)> say):say_(std::move(say)),th_([this]{run();}) {}
Show::~Show() {
  {std::lock_guard<std::mutex> l(mu_); quit_=true;}
  cv_.notify_all();
  th_.join();
}
void Show::set(bool on) {
  {std::lock_guard<std::mutex> l(mu_); on_=on; turn_++; next_.clear();}
  cv_.notify_all();
}
void Show::picture(const std::string&bin) {
  uint32_t n=0,old=0; bool had=false;
  if (!shp::unpack(bin,n)) return;
  {
    std::lock_guard<std::mutex> l(mu_);
    if (!on_) return;
    had=!next_.empty()&&shp::unpack(next_,old);
    next_=bin;
  }
  cv_.notify_all();
  if (had) say_(json{{"type","show_ack"},{"n",old}}.dump());
}
void Show::run() {
  bool up=false; uint64_t turn=0;
  auto tell=[this](const char*st,const std::string&why){
    say_(json{{"type","show_state"},{"st",st},{"why",why}}.dump(-1,' ',false,json::error_handler_t::replace));
  };
  for (;;) {
    bool on,fresh; std::string pic;
    {
      std::unique_lock<std::mutex> l(mu_);
      // looks now and then whether the student closed it: a still screen sends nothing
      auto due=[&]{return quit_||turn_!=turn||!next_.empty();};
      if (up) cv_.wait_for(l,std::chrono::milliseconds(250),due); else cv_.wait(l,due);
      if (quit_) break;
      on=on_; fresh=turn_!=turn; turn=turn_;
      pic.swap(next_);
    }
    if (!on) {
      if (up) show_close();
      up=false; continue;
    }
    if (up&&show_closed()) {
      show_close(); up=false;
      if (!fresh) {
        tell("closed","");
        std::lock_guard<std::mutex> l(mu_);
        if (turn_==turn) {on_=false; next_.clear();}
        continue;
      }
    }
    if (fresh) {
      const std::string why=up?"":show_open();
      if (!why.empty()) {
        tell("fail",why);
        std::lock_guard<std::mutex> l(mu_);
        if (turn_==turn) {on_=false; next_.clear();}
        continue;
      }
      up=true; tell("on","");
    }
    uint32_t n=0;
    if (up&&shp::unpack(pic,n)) {
      show_picture(pic.data()+shp::HDR,pic.size()-shp::HDR);
      say_(json{{"type","show_ack"},{"n",n}}.dump());
    }
  }
  if (up) show_close();
}
