#pragma once
// what the command line and the server for ai agents share: where the server is, and asking it
#include "agent/json.hpp"
#include <string>
#include <vector>
namespace client {
struct place {std::string url,pin,key;};                // pin: the first 32 digits of the certificate's sha-256, or "" for one the system trusts
std::string file();                                     // cli.json of the person who is signed in
bool load(place&p,std::string&why);                     // CI_SERVER, CI_PIN and CI_KEY go first
bool save(const place&p);
struct ans {int st=0; nlohmann::json j; std::string why;};     // why: for people, when it did not work
ans ask(const place&p,const std::string&name,const nlohmann::json&args,bool get);   // name "": the list of operations
std::string clean(const std::string&s,bool lines=false);     // without what could steer a terminal
std::string bare(const std::string&pin);                // "ab12-…" -> "ab12…", or "" when it is none
}
int mcp_main(const client::place&p,bool changes,bool destroy);
