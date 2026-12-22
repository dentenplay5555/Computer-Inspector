#include "sound.hpp"
#include <CoreAudio/CoreAudio.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>
using json=nlohmann::json;
static AudioObjectPropertyAddress at(AudioObjectPropertySelector s,AudioObjectPropertyScope c=kAudioObjectPropertyScopeGlobal,UInt32 e=0) {return {s,c,e};}
static std::string text(AudioObjectID d,AudioObjectPropertySelector s) {
  CFStringRef r=nullptr; UInt32 n=sizeof r; auto a=at(s); if (AudioObjectGetPropertyData(d,&a,0,nullptr,&n,&r)!=noErr||!r) return "";
  char b[512]; std::string o; if (CFStringGetCString(r,b,sizeof b,kCFStringEncodingUTF8)) o=b;
  CFRelease(r); return o;
}
static std::vector<AudioObjectID> devices(bool in) {
  auto a=at(kAudioHardwarePropertyDevices); UInt32 n=0; if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&a,0,nullptr,&n)!=noErr) return {};
  std::vector<AudioObjectID> v(n/sizeof(AudioObjectID)),r; if (AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,nullptr,&n,v.data())!=noErr) return {};
  for (auto d:v) {auto s=at(kAudioDevicePropertyStreams,in?kAudioObjectPropertyScopeInput:kAudioObjectPropertyScopeOutput); UInt32 k=0; if (AudioObjectGetPropertyDataSize(d,&s,0,nullptr,&k)==noErr&&k) r.push_back(d);}
  return r;
}
static AudioObjectID main_out() {AudioObjectID d=0; UInt32 n=sizeof d; auto a=at(kAudioHardwarePropertyDefaultOutputDevice); AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,nullptr,&n,&d); return d;}
template<class T> static bool get(AudioObjectID d,AudioObjectPropertyAddress a,T&v) {UInt32 n=sizeof v; return AudioObjectHasProperty(d,&a)&&AudioObjectGetPropertyData(d,&a,0,nullptr,&n,&v)==noErr;}
template<class T> static bool put(AudioObjectID d,AudioObjectPropertyAddress a,T v) {Boolean w=false; return AudioObjectHasProperty(d,&a)&&AudioObjectIsPropertySettable(d,&a,&w)==noErr&&w&&AudioObjectSetPropertyData(d,&a,0,nullptr,sizeof v,&v)==noErr;}
// the volume of all channels: the device's own, or one for the left and one for the right
static bool volume(AudioObjectID d,AudioObjectPropertyScope c,Float32&v) {if (get(d,at(kAudioDevicePropertyVolumeScalar,c),v)) return true; Float32 r; if (!get(d,at(kAudioDevicePropertyVolumeScalar,c,1),v)) return false; if (get(d,at(kAudioDevicePropertyVolumeScalar,c,2),r)) v=std::max(v,r); return true;}
static bool volume_to(AudioObjectID d,AudioObjectPropertyScope c,Float32 v) {if (put(d,at(kAudioDevicePropertyVolumeScalar,c),v)) return true; const bool l=put(d,at(kAudioDevicePropertyVolumeScalar,c,1),v),r=put(d,at(kAudioDevicePropertyVolumeScalar,c,2),v); return l||r;}
json sound_state(std::string&why) {
  json r={{"outs",json::array()},{"mics",devices(true).size()}}; const AudioObjectID d=main_out();
  for (auto x:devices(false)) r["outs"].push_back({{"id",text(x,kAudioDevicePropertyDeviceUID)},{"name",text(x,kAudioObjectPropertyName)},{"def",x==d}});
  if (!d||r["outs"].empty()) {why="no sound system"; return r;}
  Float32 v; UInt32 m=0; if (volume(d,kAudioObjectPropertyScopeOutput,v)) r["vol"]=(int)std::lround(v*100);
  r["mute"]=get(d,at(kAudioDevicePropertyMute,kAudioObjectPropertyScopeOutput),m)&&m;
  return r;
}
std::string sound_set(const json&m) {
  if (m.contains("out")&&m["out"].is_string()) {
    AudioObjectID to=0; for (auto x:devices(false)) if (text(x,kAudioDevicePropertyDeviceUID)==m["out"].get<std::string>()) to=x;
    if (!to) return "unknown device";
    if (!put(kAudioObjectSystemObject,at(kAudioHardwarePropertyDefaultOutputDevice),to)) return "failed";
  }
  const AudioObjectID d=main_out(); if (!d) return "no sound system";
  if (m.contains("vol")&&m["vol"].is_number_integer()&&!volume_to(d,kAudioObjectPropertyScopeOutput,(Float32)std::clamp(m["vol"].get<int>(),0,100)/100)) return "this device has no volume";
  if (m.contains("mute")&&m["mute"].is_boolean()&&!put(d,at(kAudioDevicePropertyMute,kAudioObjectPropertyScopeOutput),(UInt32)(m["mute"]==true))) return "this device cannot be muted";
  return "";
}
std::string sound_mics(bool off) {
  static std::map<std::string,Float32> was;                 // microphones without a mute: their level before
  bool bad=false;
  for (auto x:devices(true)) {
    UInt32 m=0; const auto c=kAudioObjectPropertyScopeInput; const auto mute=at(kAudioDevicePropertyMute,c);
    if (get(x,mute,m)&&((m!=0)==off||put(x,mute,(UInt32)off))) continue;
    const std::string id=text(x,kAudioDevicePropertyDeviceUID); Float32 v=0; if (!volume(x,c,v)) {bad=bad||off; continue;}
    if (off) {if (v>0) {was[id]=v; bad=!volume_to(x,c,0)||bad;}}
    else if (v<=0) bad=!volume_to(x,c,was.count(id)?was[id]:.7f)||bad;
  }
  return bad?"a microphone cannot be muted":"";
}
