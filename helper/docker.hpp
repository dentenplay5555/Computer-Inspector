#pragma once
// containers on this pc, for administrators (README "Docker"). it talks to docker's own api on its
// local socket (a named pipe on windows) and starts no program: this service has all rights, and the
// docker program may lie where the student can change it
#include "agent/json.hpp"
#include <string>

bool docker_here();                          // a socket is there: docker, or podman's own api
// op: docker (all lists), docker_stats, docker_log {"c","lines"}, docker_do {"c","what"}
nlohmann::json docker_op(const std::string&op,const nlohmann::json&m);
