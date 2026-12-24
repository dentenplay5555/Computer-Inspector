#pragma once
// runs one program and keeps what it says: stdout whole (to 4 MB), and the end of stderr
#include <atomic>
#include <functional>
#include <string>
#include <vector>
struct prog_res {int code=-1; std::string why,out,err;};     // why: it could not be started, or took too long
prog_res prog(const std::vector<std::string>&args,const std::vector<std::string>&env,int minutes,const std::atomic<bool>&stop,const std::function<void(const std::string&line)>&said=nullptr);
bool only_admins(const std::string&file);    // nobody without full rights can change it, or a folder above it
