#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// full-resolution viewing (README "Full-resolution view"): h.264 from the agent, passed on
// unchanged by the server, decoded in the browser.
//
//  server -> agent   {"type":"remote","on":true,"fps":60,"kbps":40000}    (upper limits) / {"type":"remote","on":false}
//                    {"type":"remote_ack","seq":n}      the browser has shown frame n
//                    {"type":"remote_key"}              the browser needs a key frame
//                    {"type":"remote_ctl","on":true|false}   mouse and keyboard; off at first
//                    {"type":"remote_in","e":[...]}     what the teacher did, in order:
//                      ["m",x,y]       pointer, 0..65535 across and down the picture
//                      ["b",n,down]    button 0 left 1 middle 2 right 3 back 4 forward; down 0/1
//                      ["w",dx,dy]     wheel, 120 a notch; right and up are positive
//                      ["k",scan,down] key as a set 1 scan code, 0xE0xx for extended keys
//                      ["r"]           let go of everything
//                    {"type":"remote_screen","id":...}  show this monitor instead
//  agent -> server   binary frames (below) and
//                    {"type":"remote_state","state":"on"|"paused"|"off"|"refused"|"failed"|"stat",...}
//                    {"type":"remote_state","state":"control","on":true|false,"why":...}
//                    "on", and "screens" when a monitor came or went, also have the monitors from
//                    left to right, "screens":[{"id","w","h","main"}], and "screen", the id of the
//                    one being sent
//  browser <-> server: the same messages (named ack, key, ctl, in, screen) on wss://<server>:8081/remote?id=<computer>
namespace rp {
// header: magic 1, flags 1 (bit 0: key frame), width 2, height 2, seq 4; big-endian, then
// the frame as annex b (start codes; a key frame carries its sps and pps)
constexpr uint8_t MAGIC=0xA2;
constexpr size_t HDR=10;
constexpr size_t MAX_FRAME=4*1024*1024;

constexpr int FPS_MIN=5, FPS_MAX=60, FPS_DEF=60;
constexpr int KBPS_MIN=1000, KBPS_MAX=60000, KBPS_DEF=40000;
constexpr int MAX_EVENTS=32;         // in one "remote_in"
constexpr size_t MAX_SCREENS=16,MAX_SCREEN_ID=100;
constexpr int MAX_SESSIONS=4;        // on the server, all computers together; one per computer

inline std::string pack(bool key,uint16_t w,uint16_t h,uint32_t seq,const std::string& data) {
  std::string s;
  s.reserve(HDR+data.size());
  auto b=[&](uint32_t v){s.push_back((char)(v&0xFF));};
  b(MAGIC); b(key?1:0);
  b(w>>8); b(w); b(h>>8); b(h);
  b(seq>>24); b(seq>>16); b(seq>>8); b(seq);
  s+=data;
  return s;
}
// looks like a frame of ours; the contents are for the browser's decoder to judge
inline bool is_frame(const std::string& s) {
  return s.size()>HDR+4&&s.size()<=HDR+MAX_FRAME&&(uint8_t)s[0]==MAGIC;
}
}
