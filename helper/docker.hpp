#pragma once
// containers on this pc, for administrators (README "Docker"). it talks to docker's own api on its
// local socket (a named pipe on windows) and starts no program: this service has all rights, and the
// docker program may lie where the student can change it
#include "agent/json.hpp"
#include <atomic>
#include <functional>
#include <initializer_list>
#include <string>

bool docker_here();                          // a socket is there: docker, or podman's own api
// what docker_make.cpp needs of it too
namespace dk {
struct ans {int st=0; std::string body,why;};
using eater=std::function<void(std::string&got)>;        // sees the answer as it grows, and may take whole lines out of it
ans ask(const char*how,const std::string&path,int wait=8000,const std::string&body="",const eater&eat=nullptr,const std::atomic<bool>*stop=nullptr);
nlohmann::json at(const nlohmann::json&j,std::initializer_list<const char*> k);      // empty when it is not there
std::string str(const nlohmann::json&j); double num(const nlohmann::json&j);
std::string enc(const std::string&s);                    // for a query
std::string sock();                                      // its address, for DOCKER_HOST
bool good_id(const std::string&s); bool good_image(const std::string&s);
}
// op: docker (all lists; "brief": only the containers), docker_stats, docker_log {"c","lines"}, docker_do {"c","what"} (remove: "volumes"), docker_image {"image"} removes one
nlohmann::json docker_op(const std::string&op,const nlohmann::json&m);
