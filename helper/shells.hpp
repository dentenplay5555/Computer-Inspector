#pragma once
// the terminals of this pc (README "Remote terminal"). they go on when nobody looks: what they printed last
// is kept in memory, and is shown again to who comes back. "view": one browser window, its id is from the server
#include "term.hpp"
#include "agent/json.hpp"
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>

class Shells {
public:
  using send=std::function<void(const std::string&)>;
  Shells(send text,send binary):say_(std::move(text)),bin_(std::move(binary)) {}
  // keep: goes on without a view. a server from before that does not ask for it
  void open(const std::string&view,const std::string&account,int cols,int rows,const std::string&by,bool keep);
  void attach(const std::string&view,const std::string&id,const std::string&by,int cols,int rows);
  void leave(const std::string&view,bool end);
  void type(const std::string&view,const std::string&data);
  void size(const std::string&view,int cols,int rows);
  void ack(const std::string&view,uint64_t n);
  void lost();                               // the server is gone: no views
  void stop();                               // this service ends, and all of them with it
  void tick();                               // now and then: ends and forgets old ones
  nlohmann::json op(const std::string&op,const nlohmann::json&m);     // terms, term_name, term_kill, term_log
private:
  struct shell;
  using ptr=std::shared_ptr<shell>;
  ptr by_view(const std::string&v);
  ptr by_id(const std::string&s);
  void drop(const ptr&s);                    // forgets one that is over
  void reader(ptr s); void sender(ptr s);
  send say_,bin_;
  std::mutex mu_;                            // before a shell's own m, never after it
  std::map<std::string,ptr> all_;            // by id
};
