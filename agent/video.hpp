#pragma once
#include <cstdint>
#include <memory>
#include <string>

// one whole screen as h.264: the one picked in screens.hpp when it is opened (and, if that one
// goes away, the one picked then). used from one thread only
class video_source {
public:
  enum class got {frame,none,unavailable};   // unavailable: try again later (locked, admin prompt)
  struct cost {int64_t cap=0,conv=0,enc=0;};   // us spent on the last frame
  virtual ~video_source()=default;
  // false with why when this pc cannot do it at all
  virtual bool open(int fps,int kbps,std::string& why)=0;
  // the screen as it is now, as annex b. none: it did not change (and always is false), or the
  // encoder gave nothing. does not wait
  virtual got next(bool always,std::string& out,bool& key)=0;
  cost last;
  virtual void force_key()=0;                // the next frame is a key frame, changed or not
  virtual void set_kbps(int kbps)=0;
  virtual int width() const=0;
  virtual int height() const=0;
  virtual std::string name() const=0;        // how it captures and encodes, for the log
};
// nullptr where there is no implementation yet (video_stub.cpp)
std::unique_ptr<video_source> make_video_source();
