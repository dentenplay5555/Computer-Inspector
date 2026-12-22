#include "sound.hpp"
#include <chrono>
using json=nlohmann::json;

void MicKeeper::set(const json&m) {
  auto is=[&](const char*k){return m.contains(k)&&m[k]==true;};
  std::lock_guard<std::mutex> l(mu_);
  off_=!is("mic"); undo_=!off_&&is("undo"); n_++;
  if (!th_.joinable()) th_=std::thread([this]{run();});
}
void MicKeeper::run() {
  uint64_t did=0; std::string last;
  for (int k=0;!end_;k++) {
    bool off,undo; uint64_t n;
    {std::lock_guard<std::mutex> l(mu_); off=off_; undo=undo_; n=n_;}
    if (n!=did||(off&&k%30==0)) {
      std::string why;
      try {if (off||undo) why=sound_mics(off);} catch (const std::exception&) {why="failed";}
      if (n!=did||why!=last) say_({{"type","periph_state"},{"mic",!off},{"why",why}});
      did=n; last=why; k=0;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}
