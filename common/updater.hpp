#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
// replaces the running program (agent, helper) by the one the server has (README "Updates"):
//   x.new    being downloaded. its sha-256 must be right and `x.new --build-info` must work
//   x.old    the one from before, until the new one has signed in
//   x.trial  the new one has not signed in yet; how often it was started
//   x.bad    why it went back to the old one, until the server knows
// a piece from the server: "U", where it belongs (8 bytes, big-endian), the bytes
class Updater {
public:
  static constexpr size_t PIECE=256*1024,HDR=9;
  static constexpr uint64_t MOST=256ull*1024*1024;
  // get: asks for the piece at that place. done: ready to start again, or why not
  Updater(std::function<void(uint64_t at)> get,std::function<void(const std::string&why)> done);
  ~Updater();
  // first thing in main(). false: this one never signed in, the old one is back; call again()
  bool start();
  std::string sha() const {return sha_;}     // of the program that is running
  std::string cannot() const;                // "" or why it cannot be replaced
  std::string failed() const {return failed_;}   // why the last update went back
  bool updated() const {return updated_||!failed_.empty();}   // the first start since an update, or after one went back
  void told();                               // the server knows that now
  void begin(const std::string&sha,uint64_t size,const std::filesystem::path&other={});   // other: not this program but that one
  void piece(const std::string&bin);
  void lost();                               // no connection: forget a download
  // once a second. true: the new program cannot sign in, the old one is back; stop, then again()
  bool tick(bool signed_in);
  // starts this program again with the same arguments. posix: only returns when that fails
  static void again(char**argv);
  static std::string sha_of(const std::filesystem::path&p);      // "" when it cannot be read
  static std::filesystem::path self();
private:
  struct sum;
  void drop();                               // with mu_
  void finish();
  bool back(const std::string&why);
  std::function<void(uint64_t)> get_;
  std::function<void(const std::string&)> done_;
  std::mutex mu_;
  std::filesystem::path to_;                 // empty: no download
  std::string want_,sha_,failed_;
  uint64_t size_=0,at_=0;
  std::ofstream out_;
  std::unique_ptr<sum> sum_;
  std::thread th_; std::atomic<bool> busy_{false};
  bool trial_=false,updated_=false; int age_=0,tidy_=0;
};
