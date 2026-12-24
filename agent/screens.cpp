#include "screens.hpp"
#include <algorithm>
#include <mutex>

namespace {
std::mutex mu;
std::string wanted,chosen;
}
void sort_screens(std::vector<screen_info>& v) {
  std::stable_sort(v.begin(),v.end(),[](const screen_info& a,const screen_info& b){return a.x!=b.x?a.x<b.x:a.y<b.y;});
}
void set_monitor(const std::string& name) {std::lock_guard<std::mutex> l(mu); wanted=name;}
void choose_screen(const std::string& id) {std::lock_guard<std::mutex> l(mu); chosen=id;}
const screen_info* pick_screen(const std::vector<screen_info>& v) {
  if (v.empty()) return nullptr;
  std::lock_guard<std::mutex> l(mu);
  for (const auto& s:v) if (!chosen.empty()&&s.id==chosen) return &s;
  for (const auto& s:v) if (!wanted.empty()&&s.id==wanted) return &s;
  for (size_t i=0;i<v.size();i++) if (wanted==std::to_string(i+1)) return &v[i];
  for (const auto& s:v) if (s.main) return &s;
  return &v[0];
}
