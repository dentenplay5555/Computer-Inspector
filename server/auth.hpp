#pragma once
// accounts and logins (see README "Accounts, logins and the audit log")
//  - auth.json next to the executable (owner-only on mac / linux):
//      {"users":[{"name":"admin","role":"admin","on":true,"salt":"…","iter":600000,"hash":"…"}]}
//    pbkdf2-hmac-sha256, never the password. a file from before accounts, {"pw":{…}}, is read as
//    the one account "admin"
//  - sessions: random tokens in an HttpOnly cookie, kept in memory (a restart logs everyone
//    out); 30 min without use or 12 h in all ends them. the role is looked up on every request
//  - wrong passwords: 5 for one name from one address locks that out for 1 min, doubling up to
//    15 min; 30 from one address in all does the same
//  - audit.log next to the executable: one line per login, change, join, ...
#include <functional>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

enum role {NOBODY=0,TEACHER=1,STAFF=2,ADMIN=3};
const char* role_name(int r);                           // "teacher", "staff", "admin", or ""
int role_of(const std::string& s);                      // NOBODY: no such role

class auth {
public:
  struct who {std::string name; int role=NOBODY; explicit operator bool() const {return role!=NOBODY;}};
  struct account {std::string name; int role=NOBODY; bool on=true; int sessions=0;};

  explicit auth(std::string dir);
  bool load(std::string& err);

  bool has_password() const;                            // is there any account?
  // the password of one account, or with an empty name of the first administrator (made, as
  // "admin", when there is none). for the server computer itself. "" when set; else why
  // ("too short", "cannot save", "unknown"); name: whose it was
  std::string set_password(const std::string& pw,std::string& name);

  // is this the password? slow on purpose (pbkdf2). an empty name means the only account.
  // why: "wrong" or "locked" (retry_s: seconds to wait)
  who verify(const std::string& ip,std::string name,const std::string& pw,std::string& why,int& retry_s);
  std::string new_session(const std::string& name);
  who session(const std::string& token,int64_t now);    // valid? (and counts as use)
  void logout(const std::string& token);
  int active(int64_t now,int64_t within_ms) const;      // dashboards seen recently

  std::vector<account> accounts() const;
  // "" when done, else why: "bad name", "bad role", "exists", "too many", "too short", "unknown",
  // "last admin", "cannot save"
  std::string add(const std::string& name,int role,const std::string& pw);
  // role NOBODY, on -1 and an empty password: as it was. a new password or turning it off ends the
  // account's sessions, except keep
  std::string change(const std::string& name,int role,int on,const std::string& pw,const std::string& keep="");
  std::string drop(const std::string& name);
  static std::string clean_name(std::string s);         // lower case; "" when it cannot be a name

  // one line in audit.log: time, address, what happened
  void audit(const std::string& ip,const std::string& what);
  std::function<void(const std::string&,const std::string&)> heard;   // the same, after it was written. set before the server starts

  static constexpr int64_t IDLE_MS=30LL*60*1000, MAX_MS=12LL*60*60*1000;

private:
  struct user {int role=NOBODY; bool on=true; std::string salt,hash; int iter=0;};
  struct sess {std::string name; int64_t created=0,seen=0;};
  struct fails {int n=0; int64_t until=0, lock_ms=0, last=0;};
  int admins() const;                                   // that can log in. call with mu_ held, like these
  int strike(const std::string& key,int most,int64_t now);   // a wrong password; seconds locked, or 0
  void end_sessions(const std::string& name,const std::string& keep);
  bool save();                                          // call with mu_ held
  std::string dir_;
  mutable std::mutex mu_;
  std::map<std::string,user> users_;                    // by name
  std::map<std::string,sess> sess_;                     // by sha-256 of the token
  std::map<std::string,fails> fail_;                    // by address, and by address and name
  void log_old();                            // moves the older part away. with log_
  std::mutex log_;
};
