// focus mode on linux. there is no common way to put a window away: hyprland and sway take
// commands on a socket and get the windows on a hidden workspace, x11 desktops minimize them
#include "focus.hpp"
#include "json.hpp"
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#ifdef HAVE_X11_FEED
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif
using json=nlohmann::json;

namespace {
std::string env(const char*n) {const char*v=std::getenv(n); return v?v:"";}
int link_to(const std::string&path) {
  sockaddr_un a{}; a.sun_family=AF_UNIX;
  if (path.empty()||path.size()>=sizeof a.sun_path) return -1;
  std::memcpy(a.sun_path,path.c_str(),path.size()+1);
  const int s=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
  if (s<0) return -1;
  timeval t{2,0}; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t); setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof t);
  if (connect(s,(sockaddr*)&a,sizeof a)!=0) {close(s); return -1;}
  return s;
}
bool read_all(int s,std::string&o,size_t n) {
  char b[65536];
  while (o.size()<n) {const ssize_t k=read(s,b,std::min(sizeof b,n-o.size())); if (k<=0) return false; o.append(b,(size_t)k);}
  return true;
}
std::map<std::string,std::string> from;      // window -> the workspace it was on
// ---- hyprland
const char*const AWAY="special:ci-focus";
std::string hypr_path() {const std::string h=env("HYPRLAND_INSTANCE_SIGNATURE"),r=env("XDG_RUNTIME_DIR"); return h.empty()||r.empty()?"":r+"/hypr/"+h+"/.socket.sock";}
std::string hypr(const std::string&q) {
  const int s=link_to(hypr_path());
  if (s<0) return "";
  std::string o;
  if (send(s,q.data(),q.size(),MSG_NOSIGNAL)==(ssize_t)q.size()) read_all(s,o,64u<<20);
  close(s); return o;
}
// newer versions take lua, older ones words
void hypr_move(const std::string&ws,const std::string&id) {
  if (hypr("/dispatch movetoworkspacesilent "+ws+",address:"+id)!="ok")
    hypr("/dispatch hl.dsp.window.move({workspace=\""+ws+"\",follow=false,window=\"address:"+id+"\"})");
}
void add(std::vector<fwin>&v,const std::string&id,int pid,const std::string&cls) {
  if (pid<=1) return;
  fwin w{id,proc_of(pid)};
  if (!cls.empty()) {w.p.also.push_back(cls); if (w.p.name.empty()) w.p.name=cls;}
  v.push_back(std::move(w));
}
std::string text(const json&j,const char*k) {return j.contains(k)&&j[k].is_string()?j[k].get<std::string>():std::string();}
std::vector<fwin> hypr_windows(bool away) {
  std::vector<fwin> v;
  const json j=json::parse(hypr("j/clients"),nullptr,false);
  if (j.is_array()) for (auto&c:j) {
    if (!c.is_object()||!c.contains("pid")||!c["pid"].is_number_integer()||!c.contains("workspace")||!c["workspace"].is_object()) continue;
    const std::string ws=text(c["workspace"],"name"),id=text(c,"address");
    if (id.empty()||(ws==AWAY)!=away) continue;
    if (!away) from[id]=ws;
    add(v,id,c["pid"].get<int>(),text(c,"class"));
  }
  return v;
}
// ---- sway
json sway(uint32_t type,const std::string&q) {
  const int s=link_to(env("SWAYSOCK"));
  if (s<0) return nullptr;
  std::string m="i3-ipc",h,o; const uint32_t n=(uint32_t)q.size();
  m.append((const char*)&n,4); m.append((const char*)&type,4); m+=q;
  uint32_t len=0;
  if (send(s,m.data(),m.size(),MSG_NOSIGNAL)==(ssize_t)m.size()&&read_all(s,h,14)) {std::memcpy(&len,h.data()+6,4); if (len<64u<<20) read_all(s,o,len);}
  close(s); return json::parse(o,nullptr,false);
}
void sway_walk(const json&n,std::string ws,std::vector<fwin>&v) {
  if (!n.is_object()) return;
  if (text(n,"type")=="workspace") ws=text(n,"name");
  if (n.contains("pid")&&n["pid"].is_number_integer()&&n.contains("id")&&n["id"].is_number_integer()&&ws!="__i3_scratch") {
    const std::string id=std::to_string(n["id"].get<int64_t>());
    from[id]=ws;
    std::string cls=text(n,"app_id");
    if (cls.empty()&&n.contains("window_properties")&&n["window_properties"].is_object()) cls=text(n["window_properties"],"class");
    add(v,id,n["pid"].get<int>(),cls);
  }
  for (const char*k:{"nodes","floating_nodes"}) if (n.contains(k)&&n[k].is_array()) for (auto&c:n[k]) sway_walk(c,ws,v);
}
#ifdef HAVE_X11_FEED
// ---- x11
Display*x11() {
  static Display*d=XOpenDisplay(nullptr);
  if (d) XSetErrorHandler([](Display*,XErrorEvent*){return 0;});   // a window can go at any moment
  return d;
}
std::vector<unsigned long> prop(Display*d,Window w,const char*name) {
  Atom t; int f=0; unsigned long n=0,left=0; unsigned char*p=nullptr; std::vector<unsigned long> v;
  if (XGetWindowProperty(d,w,XInternAtom(d,name,False),0,4096,False,AnyPropertyType,&t,&f,&n,&left,&p)==Success&&p&&f==32) v.assign((unsigned long*)p,(unsigned long*)p+n);
  if (p) XFree(p);
  return v;
}
std::vector<fwin> x11_windows() {
  std::vector<fwin> v; Display*d=x11();
  const Atom away=XInternAtom(d,"_NET_WM_STATE_HIDDEN",False);
  for (unsigned long w:prop(d,DefaultRootWindow(d),"_NET_CLIENT_LIST")) {
    bool gone=false;
    for (unsigned long s:prop(d,w,"_NET_WM_STATE")) gone=gone||s==away;
    const auto pid=prop(d,w,"_NET_WM_PID");
    if (gone||pid.empty()) continue;
    XClassHint c{}; std::string cls;
    if (XGetClassHint(d,w,&c)) {if (c.res_class) cls=c.res_class; XFree(c.res_name); XFree(c.res_class);}
    add(v,std::to_string(w),(int)pid[0],cls);
  }
  return v;
}
#endif
enum kind {none,hyprland,swaywm,xorg};
kind which() {
  static const kind k=[]{
    if (!hypr_path().empty()&&!hypr("j/version").empty()) return hyprland;
    if (!env("SWAYSOCK").empty()&&!sway(7,"").is_null()) return swaywm;
#ifdef HAVE_X11_FEED
    if (env("WAYLAND_DISPLAY").empty()&&x11()) return xorg;
#endif
    return none;
  }();
  return k;
}
}
std::string focus_cannot() {return which()==none?"this desktop does not let programs hide windows (Hyprland, Sway and X11 do, GNOME and KDE on Wayland do not)":"";}
std::vector<fwin> focus_windows() {
  from.clear();
  if (which()==hyprland) return hypr_windows(false);
  std::vector<fwin> v;
  if (which()==swaywm) sway_walk(sway(4,""),"",v);
#ifdef HAVE_X11_FEED
  if (which()==xorg) v=x11_windows();
#endif
  return v;
}
static std::map<std::string,std::string> home;   // hidden windows -> where they belong
void focus_hide(const fwin&w) {
  if (which()==hyprland) {home[w.id]=from[w.id]; hypr_move(AWAY,w.id);}
  if (which()==swaywm) {home[w.id]=from[w.id]; sway(0,"[con_id="+w.id+"] move scratchpad");}
#ifdef HAVE_X11_FEED
  if (which()==xorg) {XIconifyWindow(x11(),std::stoul(w.id),DefaultScreen(x11())); XFlush(x11());}
#endif
}
void focus_show(const fwin&w) {
  const std::string ws=home[w.id]; home.erase(w.id);
  if (which()==hyprland&&!ws.empty()) hypr_move((ws[0]>='0'&&ws[0]<='9')||ws.rfind("special",0)==0?ws:"name:"+ws,w.id);
  if (which()==swaywm&&!ws.empty()) {
    std::string q; for (char c:ws) {if (c=='"'||c=='\\') q+='\\'; q+=c;}
    sway(0,"[con_id="+w.id+"] move to workspace \""+q+"\", floating disable");
  }
#ifdef HAVE_X11_FEED
  if (which()==xorg) {XMapWindow(x11(),std::stoul(w.id)); XFlush(x11());}
#endif
}
void focus_left() {
  if (which()!=hyprland) return;
  const json j=json::parse(hypr("j/activeworkspace"),nullptr,false);
  const std::string now=j.is_object()?text(j,"name"):"";
  if (!now.empty()) for (auto&w:hypr_windows(true)) {home[w.id]=now; focus_show(w);}
}
