#pragma once
// a shell on this pc for an administrator at the dashboard (README "Remote terminal").
// term_win.cpp, term_posix.cpp
#include <memory>
#include <string>
#include <vector>

struct account {
  std::string name;
  bool admin=false;                          // may change the whole pc
  bool here=false;                           // signed in at the pc now
};
// who a terminal can be opened as, most useful first. without full rights: only who runs this
std::vector<account> term_accounts();

class Term {
public:
  virtual ~Term()=default;                   // ends what still runs in it
  // what it prints. waits; 0: it is over. one thread only
  virtual size_t read(char*b,size_t n)=0;
  virtual void write(const std::string&s)=0; // what is typed
  virtual void size(int cols,int rows)=0;
  virtual void end()=0;                      // ends it; read() then comes back. from any thread
};
// no password is needed or asked for. null: why says what went wrong
std::unique_ptr<Term> term_open(const std::string&name,int cols,int rows,std::string&why);
