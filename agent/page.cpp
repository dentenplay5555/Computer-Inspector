#include "page.hpp"
#include "desk.hpp"
#include "launch.hpp"
#include "receive.hpp"
#include "tray.hpp"
#include <ixwebsocket/IXHttpServer.h>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
using json=nlohmann::json;
namespace fs=std::filesystem;

static int64_t now_s() {return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
static std::string dump(const json&j) {return j.dump(-1,' ',false,json::error_handler_t::replace);}
static std::string field(const json&m,const char*k) {return m.contains(k)&&m[k].is_string()?m[k].get<std::string>():std::string();}
// does somebody listen there already? another student's agent on this computer, or any program.
// asked first, as windows would let two programs listen on one port
static bool taken(int port) {
  sockaddr_in a{}; a.sin_family=AF_INET; a.sin_port=htons((uint16_t)port); a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  const auto s=socket(AF_INET,SOCK_STREAM,0);
  const bool yes=connect(s,(sockaddr*)&a,sizeof a)==0;
#ifdef _WIN32
  closesocket(s);
#else
  ::close(s);
#endif
  return yes;
}
Page::Page(std::function<void(const std::string&)> text,std::function<void(const std::string&)> bin):text_(std::move(text)),bin_(std::move(bin)) {}
Page::~Page() {online(false); std::lock_guard<std::mutex> l(life_); close();}

void Page::open() {
  if (srv_) return;
  for (int p=8083;p<8093;p++) {
    if (taken(p)) continue;
    auto s=std::make_unique<ix::HttpServer>(p,"127.0.0.1",32,32);
    s->setOnConnectionCallback([this](ix::HttpRequestPtr rq,std::shared_ptr<ix::ConnectionState>){return http(rq);});
    port_=p;
    if (!s->listen().first) continue;
    s->start();
    srv_=std::move(s);
    std::cout<<"The student's page: http://127.0.0.1:"<<p<<std::endl;
    return;
  }
  std::cerr<<"The student's page could not be opened: no free port"<<std::endl;
}
void Page::close() {
  // a request that waits for the server's answer ends now: the thread that brings answers may be this one
  {std::lock_guard<std::mutex> l(mu_); ending_=true;}
  cv_.notify_all();
  tray_=false; icon();
  if (srv_) {srv_->stop(); srv_.reset();}
  ending_=false;
}
void Page::icon() {tray(tray_?"http://127.0.0.1:"+std::to_string(port_)+"/":"",news_);}
// on the desktop, on linux among the programs
void Page::shortcut(bool on,bool tell) {
  std::string why;
  if (!is_student(why)) return;
  fs::path p,was; std::string s;            // was: its name before 2026-12-21
  const std::string url="http://127.0.0.1:"+std::to_string(port_)+"/";
#ifdef _WIN32
  const GUID DESK={0xB4BFCC3A,0xDB2C,0x424C,{0xB0,0x29,0x7F,0xE9,0x9A,0x87,0xC6,0x41}};
  PWSTR d=nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(DESK,0,nullptr,&d))&&d) {p=fs::path(d)/L"สอบถามคุณครู Ask the teacher.url"; was=fs::path(d)/L"ถามครู Ask the teacher.url";}
  CoTaskMemFree(d);
  s="[InternetShortcut]\r\nURL="+url+"\r\n";
  wchar_t me[MAX_PATH]; std::string exe;
  for (DWORD i=0,n=GetModuleFileNameW(nullptr,me,MAX_PATH);n<MAX_PATH&&i<n;i++) {if (me[i]>126) {exe.clear(); break;} exe+=(char)me[i];}
  if (!exe.empty()) s+="IconFile="+exe+"\r\nIconIndex=0\r\n";    // these files are not unicode
#else
  const char*h=std::getenv("HOME");
  if (!h||!*h) return;
#ifdef __APPLE__
  p=fs::path(h)/"Desktop"/"สอบถามคุณครู Ask the teacher.webloc"; was=fs::path(h)/"Desktop"/"ถามครู Ask the teacher.webloc";
  s="<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict><key>URL</key><string>"+url+"</string></dict></plist>\n";
#else
  const char*x=std::getenv("XDG_DATA_HOME");
  const fs::path data=x&&*x?fs::path(x):fs::path(h)/".local/share",pic=data/"icons"/"hicolor"/"scalable"/"apps"/"computer-inspector-ask.svg";
  p=data/"applications"/"computer-inspector-ask.desktop";
  if (std::error_code q;on&&!fs::exists(pic,q)) {fs::create_directories(pic.parent_path(),q); std::ofstream(pic,std::ios::binary)<<TRAY_SVG;}
  s="[Desktop Entry]\nType=Application\nName=Ask the teacher\nName[th]=สอบถามคุณครู\nIcon=computer-inspector-ask\nExec=xdg-open "+url+"\nTerminal=false\nCategories=Education;\n";
#endif
#endif
  if (p.empty()) return;
  std::error_code e;
  const auto drop=[this,&e](const fs::path&p) {
    // not the one of another agent on this computer, whose page is open
    std::ifstream f(p,std::ios::binary);
    if (!f) return;
    const std::string old((std::istreambuf_iterator<char>(f)),{});
    f.close();
    const size_t k=old.find("http://127.0.0.1:");
    const int at=k==std::string::npos?0:std::atoi(old.c_str()+k+17);
    if (!at||at==port_||!taken(at)) fs::remove(p,e);
  };
  if (!was.empty()) drop(was);
  if (!on) {drop(p); return;}
  {
    std::ifstream f(p,std::ios::binary);
    if (f&&std::string((std::istreambuf_iterator<char>(f)),{})==s) return;
  }
  const bool fresh=!fs::exists(p,e);
#ifndef __APPLE__
  fs::create_directories(p.parent_path(),e);
#endif
  std::ofstream f(p,std::ios::binary|std::ios::trunc); f<<s; f.close();
#ifdef __APPLE__
  if (f) mac_icon(p.string());
#endif
  if (!f||!fresh||!tell) return;
#if defined(_WIN32)||defined(__APPLE__)
  desk_notify("Computer Inspector","สามารถส่งข้อความถึงคุณครูได้แล้ว กรุณาเปิด \"สอบถามคุณครู\" บนเดสก์ท็อป\nYou may now send messages to your teacher: please open \"Ask the teacher\" on the desktop.");
#else
  desk_notify("Computer Inspector","สามารถส่งข้อความถึงคุณครูได้แล้ว กรุณาเปิดโปรแกรม \"สอบถามคุณครู\" หรือ "+url+"\nYou may now send messages to your teacher: please open the program \"Ask the teacher\" or "+url);
#endif
}
void Page::set(const json&m) {
  const bool on=m.contains("on")&&m["on"]==true;
  const bool chat=m.contains("chat")?m["chat"]==true:on;   // an older server has no polls
  std::string news,ask,work; bool works=false;
  {
    std::lock_guard<std::mutex> l(mu_);
    state_=m;
    uint64_t top=last_;
    if (m.contains("msgs")&&m["msgs"].is_array()) for (auto&x:m["msgs"]) {
      if (!x.is_object()||!x.contains("n")||!x["n"].is_number_unsigned()) continue;
      const uint64_t n=x["n"].get<uint64_t>();
      if (n>last_&&x.contains("me")&&x["me"]==false) news=field(x,"text");
      top=std::max(top,n);
    }
    last_=top;
    if (first_) news.clear();                // from before this start
    first_=false;
    if (m.contains("poll")&&m["poll"].is_object()) {
      const json&p=m["poll"];
      const std::string id=field(p,"id");
      // asked once, and not again when this program starts anew after the answer
      if (id!=asked_&&p.contains("open")&&p["open"]==true&&p.contains("mine")&&p["mine"]==-1) ask=field(p,"q");
      asked_=id;
    }
    // each assignment once, and not when something was handed in already
    std::set<std::string> now;
    if (m.contains("works")&&m["works"].is_array()) for (auto&w:m["works"]) {
      const std::string id=field(w,"id");
      if (id.empty()) continue;
      works=true; now.insert(id);
      if (!given_.count(id)&&w.contains("files")&&w["files"].empty()) work=field(w,"title");
    }
    given_=now;
  }
  // not while the student has the page in front
  if (on&&!news.empty()&&now_s()-looked_>4) desk_notify("Computer Inspector","คำตอบจากคุณครู / Reply from your teacher: "+news);
  std::lock_guard<std::mutex> l(life_);
  if (on) open();
  else {if (srv_) std::cout<<"The student's page is closed"<<std::endl; close();}
  if (on&&!srv_) return;                     // no free port
  shortcut(on&&(chat||works),chat);
  std::string no;
#ifdef _WIN32
  tray_=on&&(chat||works);                            // as administrator a click shows the address
#else
  tray_=on&&(chat||works)&&is_student(no);
#endif
  if (!news.empty()&&now_s()-looked_>4) news_=true;
  icon();
  if ((ask.empty()&&work.empty())||!on||now_s()-looked_<=4) return;
  // the question or the assignment comes up by itself. as administrator or root only the notice does
  const std::string url="http://127.0.0.1:"+std::to_string(port_)+"/";
  std::string why;
  const bool up=is_student(why)&&open_url(url);
  if (!ask.empty()) desk_notify("Computer Inspector","คำถามจากคุณครู / Question from your teacher: "+ask+(up?"":"\n"+url));
  if (!work.empty()) desk_notify("Computer Inspector","งานที่ได้รับมอบหมาย / Assignment: "+work+(up?"":"\n"+url));
}
void Page::ack(const json&m) {
  if (!m.contains("n")||!m["n"].is_number_unsigned()) return;
  {
    std::lock_guard<std::mutex> l(mu_);
    auto i=wait_.find(m["n"].get<uint64_t>());
    if (i==wait_.end()) return;
    i->second=m;
  }
  cv_.notify_all();
}
json Page::ask(json m,const std::string*piece) {
  if (!online_||ending_) return {{"why","offline"}};
  uint64_t n;
  {std::lock_guard<std::mutex> l(mu_); n=++n_; wait_[n]=nullptr;}
  if (piece) {
    std::string s="S";
    const uint64_t at=m["at"].get<uint64_t>();
    for (int i=7;i>=0;i--) s+=(char)(n>>(8*i)&0xff);
    s+=m["f"].get<std::string>();
    for (int i=7;i>=0;i--) s+=(char)(at>>(8*i)&0xff);
    bin_(s+*piece);
  } else {m["n"]=n; text_(dump(m));}
  std::unique_lock<std::mutex> l(mu_);
  cv_.wait_for(l,std::chrono::seconds(20),[&]{return !wait_[n].is_null()||!online_||ending_;});
  json a=wait_[n]; wait_.erase(n);
  if (a.is_null()) return {{"why",online_?"no answer":"offline"}};
  if (!(a.contains("ok")&&a["ok"]==true)&&field(a,"why").empty()) a["why"]="failed";
  return a;
}
std::shared_ptr<ix::HttpResponse> Page::http(const std::shared_ptr<ix::HttpRequest>&rq) {
  ix::WebSocketHttpHeaders head;
  head["Cache-Control"]="no-store"; head["X-Content-Type-Options"]="nosniff"; head["X-Frame-Options"]="DENY"; head["Referrer-Policy"]="no-referrer";
  auto reply=[&](int c,const json&j){head["Content-Type"]="application/json"; return std::make_shared<ix::HttpResponse>(c,c==200?"OK":"Error",ix::HttpErrorCode::Ok,head,dump(j));};
  auto h=[&](const char*k){auto i=rq->headers.find(k); return i==rq->headers.end()?std::string():i->second;};
  // only for a page that this program has made itself: no other website may write in the student's name
  const std::string at=":"+std::to_string(port_),host=h("Host"),from=h("Origin");
  if ((host!="127.0.0.1"+at&&host!="localhost"+at)||(!from.empty()&&from!="http://"+host)) return reply(403,{{"why","not from here"}});
  const std::string u=rq->uri.substr(0,rq->uri.find('?'));
  if (rq->method=="GET") {
    if (u=="/") {
      head["Content-Type"]="text/html; charset=utf-8";
      head["Content-Security-Policy"]="default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; img-src data:; base-uri 'none'; form-action 'none'";
      return std::make_shared<ix::HttpResponse>(200,"OK",ix::HttpErrorCode::Ok,head,PAGE_HTML);
    }
    if (u!="/state") return reply(404,{{"why","not found"}});
    if (rq->uri=="/state?front") {looked_=now_s(); if (news_.exchange(false)) icon();}
    std::lock_guard<std::mutex> l(mu_);
    return reply(200,{{"online",online_.load()},{"hand",state_.is_object()&&state_.contains("hand")&&state_["hand"]==true},{"msgs",state_.is_object()&&state_.contains("msgs")?state_["msgs"]:json::array()},
      {"help",state_.is_object()&&state_.contains("help")?state_["help"]:json()},
      {"chat",!(state_.is_object()&&state_.contains("chat"))||state_["chat"]==true},{"poll",state_.is_object()&&state_.contains("poll")?state_["poll"]:json()},{"works",state_.is_object()&&state_.contains("works")?state_["works"]:json::array()}});
  }
  if (rq->method!="POST") return reply(405,{{"why","method"}});
  const std::string type=h("Content-Type");
  json a;
  if (u=="/piece") {
    const std::string f=h("X-File"),p=h("X-At");
    if (type!="application/octet-stream"||f.size()!=16||p.empty()||p.size()>12||p.find_first_not_of("0123456789")!=std::string::npos||rq->body.empty()||rq->body.size()>1024*1024) return reply(400,{{"why","bad"}});
    a=ask({{"f",f},{"at",(uint64_t)std::stoull(p)}},&rq->body);
  } else {
    if (type!="application/json"||rq->body.size()>64*1024) return reply(400,{{"why","bad"}});
    const json j=json::parse(rq->body,nullptr,false);
    if (!j.is_object()) return reply(400,{{"why","bad"}});
    if (u=="/say") a=ask({{"type","ask"},{"text",field(j,"text")}});
    else if (u=="/vote"&&j.contains("i")&&j["i"].is_number_unsigned()) a=ask({{"type","vote"},{"p",field(j,"p")},{"i",j["i"]}});
    else if (u=="/hand") a=ask({{"type","hand"},{"on",j.contains("on")&&j["on"]==true},{"text",field(j,"text")}});
    else if (u=="/file"&&j.contains("size")&&j["size"].is_number_unsigned()) a=ask({{"type","ask_file"},{"name",field(j,"name")},{"size",j["size"]}});
    else if (u=="/hand-in"&&j.contains("size")&&j["size"].is_number_unsigned()) a=ask({{"type","hand_in"},{"w",field(j,"w")},{"student",field(j,"student")},{"name",field(j,"name")},{"size",j["size"]}});
    else return reply(404,{{"why","not found"}});
  }
  return reply(field(a,"why").empty()?200:409,a);
}
