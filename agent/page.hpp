#pragma once
#include "json.hpp"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
namespace ix {class HttpServer; struct HttpRequest; struct HttpResponse;}
// the student's page (README "Student messages", "Polls"): writing to the teacher, sending files,
// raising a hand, answering a poll. a small web page that only this computer can open, as
// http://127.0.0.1:8083, with a shortcut on the desktop. there while the teacher allows it or asks
class Page {
public:
  Page(std::function<void(const std::string&)> text,std::function<void(const std::string&)> bin);   // to the server
  ~Page();
  void set(const nlohmann::json&m);          // "desk" from the server: on, hand, msgs
  void ack(const nlohmann::json&m);          // "ask_ack": the answer to a request
  void online(bool on) {online_=on; if (!on) cv_.notify_all();}
private:
  std::shared_ptr<ix::HttpResponse> http(const std::shared_ptr<ix::HttpRequest>&rq);
  nlohmann::json ask(nlohmann::json m,const std::string*piece=nullptr);    // sends and waits; "why" when it did not work
  void open();
  void close();
  void shortcut(bool on,bool tell);          // tell: that messages may be sent, when it is new
  void icon();                               // in the notification area
  std::set<std::string> given_;              // the assignments that were shown
  std::string asked_;                        // the last poll that was shown
  std::function<void(const std::string&)> text_,bin_;
  std::mutex life_;                          // opening and closing
  std::unique_ptr<ix::HttpServer> srv_; int port_=0;
  std::mutex mu_; std::condition_variable cv_;
  nlohmann::json state_; uint64_t last_=0,n_=0; bool first_=true;
  std::map<uint64_t,nlohmann::json> wait_;   // null: no answer yet
  std::atomic<bool> online_{false},ending_{false};
  std::atomic<bool> tray_{false},news_{false};   // the icon is there; an answer was not seen yet
  std::atomic<int64_t> looked_{0};           // when the page was last in front
};
extern const char*const PAGE_HTML;           // page_html.cpp
