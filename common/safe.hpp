#pragma once
#include <exception>
#include <iostream>
// one thing that goes wrong must not end the whole program: it is written down, and the rest goes on.
// true: it went well. crashes inside a driver or the system itself are not caught by this
template<class F> bool safe(const char*what,F&&f) {
  try {f(); return true;}
  catch (const std::exception&e) {std::cerr<<what<<" failed: "<<e.what()<<std::endl;}
  catch (...) {std::cerr<<what<<" failed"<<std::endl;}
  return false;
}
