#pragma once
// between the server and the helper on a pc (helper/main.cpp). text messages are json; what a
// terminal prints and what is typed are binary: "T", the terminal's id, the bytes
#include <cstddef>
#include <string>

namespace hp {
constexpr size_t SID=16;                     // characters of a terminal's id
constexpr int MAX_PC=4,MAX_ALL=24;           // terminals at once, on one pc and in all
constexpr size_t WINDOW=256*1024;            // printed, but not shown by the browser yet
constexpr size_t MAX_IN=64*1024;             // typed or pasted, in one message
inline std::string key_id(const std::string&id) {return id+"#helper";}   // '#' is in no computer's id
inline std::string pack(const std::string&t,const char*b,size_t n) {std::string s; s.reserve(1+SID+n); s+='T'; s+=t; s.append(b,n); return s;}
inline bool unpack(const std::string&s,std::string&t,std::string&d) {
  if (s.size()<1+SID||s[0]!='T') return false;
  t=s.substr(1,SID); d=s.substr(1+SID);
  return true;
}
}
