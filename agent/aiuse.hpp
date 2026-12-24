#pragma once
#include "json.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
// how much the person who is signed in used AI coding tools, from the records these keep on the computer themselves
// (README "AI usage"). only counts, the model's name and the day leave this class: no text, no file or project names.
// reads what is new since the last time; remembers nothing between two starts of the agent
class AiUse {
public:
  static constexpr int DAYS=90;
  explicit AiUse(std::filesystem::path home);              // the person's folder
  // {ai:true, who, tools:{claude:{days:{"2026-12-24":{model:[requests,input,output,cache read,cache write]}}, limit:{used,minutes,resets}}}}
  // input: without what came from a cache. output: with the thinking
  nlohmann::json look();
private:
  using use=std::array<int64_t,5>;
  struct file {uint64_t at=0,size=0; std::filesystem::file_time_type time; use sum{}; std::string model;};
  void lines(const std::filesystem::path&p,const std::string&tool);
  void line(const std::string&tool,const std::string&l,file&f);
  void whole(const std::filesystem::path&p,const std::string&tool); void opencode(const std::filesystem::path&db);
  void one(const std::string&tool,const std::string&id,std::string model,const std::string&day,use u);     // the same id again: only what is more than before
  bool fresh(const std::filesystem::path&p,file*&f);
  template<class F> void each(const std::filesystem::path&dir,const std::string&ext,F&&f);
  std::filesystem::path home_; std::string first_;         // first_: the oldest day that counts
  std::map<std::string,file> files_; std::unordered_map<uint64_t,use> seen_;
  std::map<std::string,std::map<std::string,std::map<std::string,use>>> sum_; nlohmann::json limit_;
};
