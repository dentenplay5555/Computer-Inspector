#pragma once
// the documented api (README "API"): GET and POST /api/v1/<name>, with a key. every operation is in one table, api::ops();
// the documentation, the command line tool and the tools for ai agents are made from it, and a key reaches nothing else.
#include "agent/json.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>
namespace api {
enum kind {READ=1,CHANGE=2,DESTROY=3};                  // DESTROY: people can lose work, or something has to be made again
struct arg {const char*name,*type; bool need; const char*say; std::vector<std::string> one={};};       // type: string, integer, boolean, list (of strings)
struct op {
  const char*name; kind k; const char*path; const char*say; std::vector<arg> args={};
  nlohmann::json fixed=nullptr;                         // goes into the inner request as it is
  const char*take="";                                   // only this part of the answer
  bool get() const {return k==READ&&fixed.is_null()&&!post;}
  bool post=false;                                      // reads with a POST inside
  std::map<std::string,std::string> as={};              // the inner name of an argument, when it is another one
};
const std::vector<op>&ops();
const op*find(const std::string&name);
nlohmann::json say(const op&o,int role);                // {name, kind, method, role, about, args:[{name,type,need,about,one}]}
// checks what was sent against the table. "" and the inner request (path and body), or what is wrong
std::string inner(const op&o,const nlohmann::json&in,std::string&path,nlohmann::json&body);

// api.json (owner only): the sha-256 of each key, never the key. a key works as long as the account that made it is an
// administrator who can log in
class keys {
public:
  struct key {std::string id,name,hash,by,ip; int role=0,may=READ; int64_t made=0,until=0,last=0;};    // may: the most it can do, a kind. until 0: no end
  void open(const std::filesystem::path&f);
  std::string add(key k,std::string&token);             // "" or "name", "exists", "full", "cannot save"
  bool drop(const std::string&id,key&was);
  std::vector<key> all() const;
  // why: "key" (not known), "over" (too old) or "many" (more than 600 requests in a minute)
  bool use(const std::string&token,const std::string&ip,int64_t now,key&k,std::string&why);
  bool strike(const std::string&ip,int64_t now);        // a wrong key: true when this one is to be written down (once a minute for an address)
  void flush(int64_t now,bool force=false);
private:
  bool save(); struct rate {double left=100; int64_t at=0;};
  mutable std::mutex mu_; std::filesystem::path file_; std::map<std::string,key> v_; std::map<std::string,rate> rate_; std::map<std::string,int64_t> bad_; bool dirty_=false; int64_t saved_=0;
};
}
