#pragma once
#include "agent/json.hpp"
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
// things that somebody takes care of, from the first word to the end: students who need help (README "Assistance
// queue") and incidents (README "Incidents"). one object for each of the two, with its own file and lock.
// state: help  wait, assigned, helping, done, gone (the student no longer needs it)
//        inc   open, ack, work, done
class cases {
public:
  static constexpr size_t KEEP=500,MOST_EV=60,MOST_OPEN=300;     // KEEP: closed ones
  struct ev {int64_t at=0; std::string by,what,text;};     // what: a state, "note", "owner", "clear", "again"
  struct item {
    std::string id,key,kind,title,text,st,owner,by;        // key: what it is about, one open one for each. by: who made it, "" the server or the student
    std::vector<std::string> pcs; int64_t at=0,upd=0,begun=0,done=0,clear=0; int times=1;    // begun: somebody took care of it. clear: the cause ended. times: how often it came
    std::vector<ev> evs;
    bool open() const {return !done;}
  };
  cases(std::string first,std::vector<std::string> states):first_(std::move(first)),states_(std::move(states)) {}
  void open(const std::filesystem::path&file);
  std::vector<item> list(bool closed) const;               // open ones oldest first; closed ones newest first
  bool get(const std::string&id,item&i) const;
  bool find(const std::string&key,item&i) const;           // the open one with this key
  // "": added (i.id is set); "open": there is one with this key already, i is that one; "full"
  std::string add(item&i,int64_t now);
  // st, owner, note: nullptr keeps it. upd: what the person had on the screen; 0: any. "" or "unknown", "changed", "state"
  std::string set(const std::string&id,const std::string&by,int64_t upd,const std::string*st,const std::string*owner,const std::string*note,int64_t now,item&i);
  // the cause of an incident: here again (a new one, or the one that ended by itself in the last day), or over
  void cause(item i,int64_t now,item&o,bool&fresh);
  void over(const std::string&key,int64_t now);
  std::vector<item> tick(int64_t now,int64_t quiet_ms,int64_t old_ms);      // closes: nobody took it and its cause is over for quiet_ms; open for old_ms. 0: never
private:
  void save();                                             // these with mu_
  void end(item&i,const std::string&st,const std::string&by,const std::string&why,int64_t now);
  static void say(item&i,int64_t at,const std::string&by,const std::string&what,const std::string&text);
  std::string first_; std::vector<std::string> states_;    // the last two of them, "done" and "gone", close it
  mutable std::mutex mu_;
  std::filesystem::path file_;
  std::deque<item> v_;                                     // newest first
};
nlohmann::json case_json(const cases::item&i,bool all);    // all: with what happened
