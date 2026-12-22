#pragma once
#include "json.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
// the sound of the person who is signed in (README "Sound and devices"). sound_win.cpp: core audio;
// sound_linux.cpp: pactl, of pulseaudio and pipewire; sound_mac.cpp: core audio. none of them throws
// {outs:[{id,name,def}], vol: 0-100 (left out: this device has none), mute, mics: how many}. why: "" or why not
nlohmann::json sound_state(std::string&why);
std::string sound_set(const nlohmann::json&m);              // any of vol, mute, out (an id from the list). "" or why not
std::string sound_mics(bool off);                           // mutes every microphone, or the ones that are muted on again. "" or why not

// keeps the microphones muted while the teacher wants it: students can unmute them, so it looks every 3 s
class MicKeeper {
public:
  explicit MicKeeper(std::function<void(const nlohmann::json&)> say):say_(std::move(say)) {}
  ~MicKeeper() {end_=true; if (th_.joinable()) th_.join();}
  void set(const nlohmann::json&m);                         // {type:"periph", mic: allowed, undo: was off before}
private:
  void run();
  std::function<void(const nlohmann::json&)> say_;
  std::mutex mu_; bool off_=false,undo_=false; uint64_t n_=0;
  std::atomic<bool> end_{false}; std::thread th_;
};
