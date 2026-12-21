#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
// the certificate for the "blocked" page over https (README "Blocked page"): a certificate
// authority of this server's own, which the guard makes the student pcs trust. whoever has its key
// can pretend to be any website to them, so it is off until an administrator turns it on, stays in
// one file only this account can read (webca.pem), and signs nothing but blocked names
class webca {
public:
  static std::unique_ptr<webca> load(const std::string&dir);              // null: there is none
  static std::unique_ptr<webca> make(const std::string&dir,std::string&err);   // a new key; the old one is gone
  static bool drop(const std::string&dir);   // deletes it
  ~webca();
  std::string pem() const {return pem_;}     // the certificate, without the key
  std::string fp() const {return fp_;}
  int64_t since() const {return since_;}     // ms
  int64_t until() const {return until_;}
  // one browser: a tls handshake for a name that may() be answered, then the page
  void serve(intptr_t sock,int64_t ms,const std::function<bool(const std::string&name)>&may,const std::string&page);
private:
  struct inner; struct leaf;
  webca();
  bool read(const std::string&all);
  std::shared_ptr<leaf> leaf_for(const std::string&name);
  std::unique_ptr<inner> in_;
  std::string pem_,fp_; int64_t since_=0,until_=0;
  std::mutex mu_;
  std::map<std::string,std::shared_ptr<leaf>> made_;   // guarded by mu_
};
