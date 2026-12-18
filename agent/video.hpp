#pragma once
#include <memory>
#include <string>

// the whole primary screen as h.264. used from one thread only
class video_source {
public:
  enum class got {frame,none,unavailable};   // unavailable: try again later (locked, admin prompt)
  virtual ~video_source()=default;
  // false with why when this pc cannot do it at all
  virtual bool open(int fps,int kbps,std::string& why)=0;
  // waits up to wait_ms for the screen to change, then encodes it. out: annex b
  virtual got next(int wait_ms,std::string& out,bool& key)=0;
  virtual void force_key()=0;                // the next frame is a key frame, changed or not
  virtual void set_kbps(int kbps)=0;
  virtual int width() const=0;
  virtual int height() const=0;
  virtual std::string name() const=0;        // how it captures and encodes, for the log
};
// nullptr where there is no implementation yet (video_stub.cpp)
std::unique_ptr<video_source> make_video_source();
