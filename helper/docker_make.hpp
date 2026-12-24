#pragma once
// new containers, images and compose projects (README "Docker"). it can take minutes, so on a thread of its own, one after the other
//   server: {"type":"docker_make",job,kind,"risky"?,...}
//     run:  image, name, cmd[], env[], ports[{host,inside,proto,open}], mounts[{from,to,ro}], mem (MB), cpus, restart, privileged, hostnet, fresh
//     pull: image      up: project, yaml      down: project, volumes
//   helper: {"type":"docker_job",job,st,text,pct,why,note,risks[]}   st: run, ok, fail, ask (risks: what has to be confirmed first)
//           {"type":"docker_jobs","list":[...]}                      after signing in: the ones it knows
#include "agent/json.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
std::vector<std::string> run_risks(const nlohmann::json&m);
std::vector<std::string> compose_risks(const nlohmann::json&config,const std::string&dir);
bool compose_here();
class DockerMaker {
public:
  using text=std::function<void(const nlohmann::json&)>;
  explicit DockerMaker(text say);
  ~DockerMaker();
  void push(const nlohmann::json&m);
  void known();                              // tells the server all it knows
private:
  void run(); nlohmann::json one(const nlohmann::json&m); std::string pull(const std::string&job,const std::string&image);
  nlohmann::json make(const nlohmann::json&m); nlohmann::json compose(const nlohmann::json&m);
  void tell(const std::string&job,nlohmann::json s);
  text say_; std::mutex mu_; std::condition_variable cv_; std::deque<nlohmann::json> q_; std::map<std::string,nlohmann::json> st_; std::deque<std::string> order_;
  std::atomic<bool> stop_{false}; std::thread th_;
};
