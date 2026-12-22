#include "sound.hpp"
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <algorithm>
#include <cmath>
using json=nlohmann::json;
namespace {
template<class T> struct ptr {T*p=nullptr; ~ptr() {if (p) p->Release();} T*operator->() const {return p;} T**operator&() {return &p;} explicit operator bool() const {return p!=nullptr;} ptr()=default; ptr(const ptr&)=delete; ptr&operator=(const ptr&)=delete;};
struct com {HRESULT r=CoInitializeEx(nullptr,COINIT_MULTITHREADED); ~com() {if (SUCCEEDED(r)) CoUninitialize();}};
// how the sound settings of windows choose the device: not documented, the same since windows 7
struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) IPolicyConfig:IUnknown {
  virtual HRESULT STDMETHODCALLTYPE a1(PCWSTR,void**)=0; virtual HRESULT STDMETHODCALLTYPE a2(PCWSTR,INT,void**)=0; virtual HRESULT STDMETHODCALLTYPE a3(PCWSTR)=0; virtual HRESULT STDMETHODCALLTYPE a4(PCWSTR,void*,void*)=0;
  virtual HRESULT STDMETHODCALLTYPE a5(PCWSTR,INT,INT64*,INT64*)=0; virtual HRESULT STDMETHODCALLTYPE a6(PCWSTR,INT64*)=0; virtual HRESULT STDMETHODCALLTYPE a7(PCWSTR,void*)=0; virtual HRESULT STDMETHODCALLTYPE a8(PCWSTR,void*)=0;
  virtual HRESULT STDMETHODCALLTYPE a9(PCWSTR,const PROPERTYKEY&,PROPVARIANT*)=0; virtual HRESULT STDMETHODCALLTYPE a10(PCWSTR,const PROPERTYKEY&,PROPVARIANT*)=0;
  virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR,ERole)=0; virtual HRESULT STDMETHODCALLTYPE a12(PCWSTR,INT)=0;
};
const CLSID POLICY={0x870af99c,0x171d,0x4f9e,{0xaf,0x0d,0xe6,0x3d,0xf4,0x0c,0x2b,0xc9}};
std::string u8(const wchar_t*w) {const int n=WideCharToMultiByte(CP_UTF8,0,w,-1,nullptr,0,nullptr,nullptr); std::string s(n>0?n-1:0,0); if (n>1) WideCharToMultiByte(CP_UTF8,0,w,-1,s.data(),n,nullptr,nullptr); return s;}
std::string id_of(IMMDevice*d) {LPWSTR w=nullptr; std::string s; if (d&&SUCCEEDED(d->GetId(&w))) {s=u8(w); CoTaskMemFree(w);} return s;}
bool start(ptr<IMMDeviceEnumerator>&e) {return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),(void**)&e));}
bool volume(IMMDevice*d,ptr<IAudioEndpointVolume>&v) {return d&&SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_ALL,nullptr,(void**)&v));}
}
json sound_state(std::string&why) {
  json r={{"outs",json::array()},{"mics",0}}; com c; ptr<IMMDeviceEnumerator> e; if (!start(e)) {why="no sound system"; return r;}
  ptr<IMMDevice> d; e->GetDefaultAudioEndpoint(eRender,eMultimedia,&d); const std::string def=id_of(d.p);
  ptr<IMMDeviceCollection> l; UINT n=0; if (SUCCEEDED(e->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&l))) l->GetCount(&n);
  for (UINT i=0;i<n;i++) {
    ptr<IMMDevice> x; if (FAILED(l->Item(i,&x))) continue;
    ptr<IPropertyStore> p; std::string name; PROPVARIANT v; PropVariantInit(&v);
    if (SUCCEEDED(x->OpenPropertyStore(STGM_READ,&p))&&SUCCEEDED(p->GetValue(PKEY_Device_FriendlyName,&v))&&v.vt==VT_LPWSTR) name=u8(v.pwszVal);
    PropVariantClear(&v); const std::string id=id_of(x.p); r["outs"].push_back({{"id",id},{"name",name},{"def",id==def}});
  }
  ptr<IMMDeviceCollection> m; UINT k=0; if (SUCCEEDED(e->EnumAudioEndpoints(eCapture,DEVICE_STATE_ACTIVE,&m))) m->GetCount(&k);
  r["mics"]=k;
  if (def.empty()) {why="no sound system"; return r;}
  ptr<IAudioEndpointVolume> v; float f=0; BOOL b=FALSE;
  if (volume(d.p,v)) {if (SUCCEEDED(v->GetMasterVolumeLevelScalar(&f))) r["vol"]=(int)std::lround(f*100); r["mute"]=SUCCEEDED(v->GetMute(&b))&&b;}
  return r;
}
std::string sound_set(const json&m) {
  com c; ptr<IMMDeviceEnumerator> e; if (!start(e)) return "no sound system";
  if (m.contains("out")&&m["out"].is_string()) {
    const std::string to=m["out"].get<std::string>(); ptr<IMMDeviceCollection> l; UINT n=0; bool found=false;
    if (SUCCEEDED(e->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&l))) l->GetCount(&n);
    for (UINT i=0;i<n&&!found;i++) {ptr<IMMDevice> x; if (SUCCEEDED(l->Item(i,&x))) found=id_of(x.p)==to;}
    if (!found) return "unknown device";
    ptr<IPolicyConfig> p; const std::wstring w(to.begin(),to.end());
    if (FAILED(CoCreateInstance(POLICY,nullptr,CLSCTX_ALL,__uuidof(IPolicyConfig),(void**)&p))) return "this system does not allow it";
    if (FAILED(p->SetDefaultEndpoint(w.c_str(),eConsole))||FAILED(p->SetDefaultEndpoint(w.c_str(),eMultimedia))) return "failed";
    p->SetDefaultEndpoint(w.c_str(),eCommunications);
  }
  const bool vol=m.contains("vol")&&m["vol"].is_number_integer(),mute=m.contains("mute")&&m["mute"].is_boolean(); if (!vol&&!mute) return "";
  ptr<IMMDevice> d; ptr<IAudioEndpointVolume> v; if (FAILED(e->GetDefaultAudioEndpoint(eRender,eMultimedia,&d))||!volume(d.p,v)) return "no sound system";
  if (vol&&FAILED(v->SetMasterVolumeLevelScalar((float)std::clamp(m["vol"].get<int>(),0,100)/100,nullptr))) return "failed";
  if (mute&&FAILED(v->SetMute(m["mute"]==true,nullptr))) return "failed";
  return "";
}
std::string sound_mics(bool off) {
  com c; ptr<IMMDeviceEnumerator> e; if (!start(e)) return "no sound system";
  ptr<IMMDeviceCollection> l; UINT n=0; bool bad=false; if (SUCCEEDED(e->EnumAudioEndpoints(eCapture,DEVICE_STATE_ACTIVE,&l))) l->GetCount(&n);
  for (UINT i=0;i<n;i++) {ptr<IMMDevice> x; ptr<IAudioEndpointVolume> v; BOOL b=FALSE; if (FAILED(l->Item(i,&x))||!volume(x.p,v)) {bad=true; continue;} if (SUCCEEDED(v->GetMute(&b))&&(b!=FALSE)!=off) bad=FAILED(v->SetMute(off,nullptr))||bad;}
  return bad?"a microphone cannot be muted":"";
}
