#include <iostream>
#include <thread>
#include <chrono>
#include <atomic>
#include <csignal>
#include <cstring>
#include <cstdlib>
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include "metric.hpp"
#include "pin.hpp"
#include "keystore.hpp"
#include "autostart.hpp"
#include "sound.hpp"
#include "common/safe.hpp"
#include "common/stream_proto.hpp"
#include "stream.hpp"
#include "desk.hpp"
#include "lock.hpp"
#include "draw.hpp"
#include "block.hpp"
#include "launch.hpp"
#include "receive.hpp"
#include "page.hpp"
#include "show.hpp"
#include "../common/show_proto.hpp"
#include "tray.hpp"
#include "focus.hpp"
#include "trash.hpp"
#include "netid.hpp"
#include "look.hpp"
#include "common/filer.hpp"
#include "common/updater.hpp"
#include "common/build_mark.hpp"
#include "events.hpp"
#ifdef _WIN32
#include "webset.hpp"
#endif
#include "remote.hpp"
#include "screens.hpp"
#include "common/tlspin.hpp"
#include "common/keys.hpp"
#include "common/exedir.hpp"
#include <ixwebsocket/IXSocketTLSOptions.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>
#include <stdexcept>
#ifdef _WIN32
  constexpr const char* osname="windows";
#elif defined(__APPLE__)
  constexpr const char* const osname="macos";
#else 
  constexpr const char* const osname="linux";
#endif
using json=nlohmann::json;
std::atomic<bool> r{1};
std::atomic<bool> refused{false};   // the server said no for good: exit with an error
void hde(int) {r=0;}
int main(int argc, char *argv[]) {
  if (argc==2&&std::string(argv[1])=="--build-info") {std::cout<<CI_MARK("agent")<<std::endl; return 0;}
  // what "AI usage" would say about the person who runs this. with "again": once more for every line that is typed
  if ((argc==2||argc==3)&&std::string(argv[1])=="--ai-usage") {
    std::string l; do std::cout<<look_ai().dump(argc==3?-1:2)<<std::endl; while (argc==3&&std::getline(std::cin,l));
    return 0;
  }
#ifdef __APPLE__
  if (argc==2&&std::string(argv[1])=="--banner-window") return banner_main();
  if (argc==2&&std::string(argv[1])=="--tray-window") return tray_main();
#endif
#ifndef _WIN32
  if ((argc==2||argc==3)&&std::string(argv[1])=="--lock-window") return lock_main(argc==3?argv[2]:"");
  if (argc==2&&std::string(argv[1])=="--show-window") return show_main();
  if (argc==7&&std::string(argv[1])=="--draw-window") return draw_main({argv+2,argv+7});
#endif
  char hn[200+200];
  ix::initNetSystem();
  if (!tls_global_init()) {std::cerr<<"Error: TLS could not be initialised\n"; return 1;}
  ix::WebSocket ws;
  int stau=ghn(hn,sizeof(hn));
  if (stau!=0) std::strcpy(hn, "unknown");
  std::signal(SIGINT, hde);
#ifndef _WIN32
  for (int s:{SIGTERM,SIGHUP}) std::signal(s,hde);   // a shutdown, or the desktop's end
#endif
  std::string id=hn,port="8080",host="127.0.0.1",surl,pin,joinkey,keyfile=exe_dir()+"/agent.key";
  bool id_given=false;
  bool no_view=false;                    // --no-view: refuse screen viewing
  bool no_remote=false;                  // --no-remote: refuse the full-resolution view
  bool no_control=false;                 // --no-control: refuse messages, locking, shutdown, blocking programs, mouse and keyboard
  [[maybe_unused]] bool no_web_setup=false;   // --no-web-setup: does not point windows at the website filter by itself
  bool no_autostart=false,background=false;   // --no-autostart: is not started by itself. --background: it was
  std::vector<std::string> rest;         // for the next start by itself: all but the secrets and what depends on the folder
  for (int i=1;i<argc;i++) {
    const int from=i;
    bool keep=true;
    if (std::string(argv[i])=="--server"&&i+1<argc) surl=argv[++i];
    else if (std::string(argv[i])=="--id"&&i+1<argc) {
      if (std::strlen(argv[i+1])<=100) {id=argv[++i]; id_given=true;}
      else std::cerr<<"id too long using "<<id<<" as id\n";
    }
    else if (std::string(argv[i])=="--port"&&i+1<argc) {
      try {
        int p=std::stoi(argv[++i]);
        if (p>=1&&p<=65535) port=std::to_string(p);
      } catch (const std::invalid_argument&e) {
        std::cerr<<"invalid_argument error"<<'\n'<<"using default port 8080...\n";
      } catch (std::out_of_range&e) {
        std::cerr<<"out_of_range error"<<'\n'<<"using default port 8080...\n";
      }
    }
    else if (std::string(argv[i])=="--host"&&i+1<argc) host=argv[++i];
    else if (std::string(argv[i])=="--pin"&&i+1<argc) {pin=argv[++i]; keep=false;}
    else if (std::string(argv[i])=="--join-key"&&i+1<argc) {joinkey=argv[++i]; keep=false;}
    else if (std::string(argv[i])=="--join-key-file"&&i+1<argc) {
      keep=false;
      // on the server pc itself: the join key from the server's agents.json
      std::ifstream f(argv[++i]);
      json jf=json::parse(f,nullptr,false);
      if (jf.is_discarded()||!jf.is_object()||!jf.contains("join_key")||!jf["join_key"].is_string()) {
        std::cerr<<"Error: no join key in "<<argv[i]<<'\n';
        return 2;
      }
      joinkey=jf["join_key"].get<std::string>();
    }
    else if (std::string(argv[i])=="--key-file"&&i+1<argc) {keyfile=std::filesystem::absolute(argv[++i]).string(); keep=false;}
    else if (std::string(argv[i])=="--no-view") no_view=true;
    else if (std::string(argv[i])=="--no-control") no_control=true;
    else if (std::string(argv[i])=="--no-remote") no_remote=true;
    else if (std::string(argv[i])=="--no-web-setup") no_web_setup=true;
    else if (std::string(argv[i])=="--no-autostart") no_autostart=true;
    else if (std::string(argv[i])=="--background") {background=true; keep=false;}
    else if (std::string(argv[i])=="--monitor"&&i+1<argc) set_monitor(argv[++i]);
    else if (std::string(argv[i])=="--pin-file"&&i+1<argc) {
      // on the server pc itself: take the pin from the server's certificate file
      std::string err;
      keep=false;
      if (!pin_from_cert_file(argv[++i],pin,err)) {std::cerr<<"Error: "<<err<<'\n'; return 2;}
    }
    if (keep) rest.insert(rest.end(),argv+from,argv+i+1);
  }
  if (background) hide_console();
  Single single(keyfile);
  if (!single.wait(5000)) {
    std::cerr<<"Error: the agent is running on this computer already. End it first to start it with other options.\n";
    return 4;
  }
  // updates from the server (README "Updates")
  std::atomic<bool> authed{false},fresh{false};   // fresh: start again, as the new program
  Updater updater([&ws](uint64_t at){ws.send(json{{"type","update_get"},{"at",at}}.dump());},
    [&ws,&fresh](const std::string&why){
      ws.send(json{{"type","update_done"},{"ok",why.empty()},{"why",why}}.dump());
      if (why.empty()) {std::this_thread::sleep_for(std::chrono::milliseconds(500)); fresh=true; r=0;}
    });
  if (!updater.start()) {single.release(); Updater::again(argv); return 1;}
  // the server is only trusted with its certificate pin (shown in the server window and log)
  if (pin.empty()) {
    std::cerr<<"Error: --pin is missing. Copy it from the server window or the server log\n"
               "       (\"Agent pin: ...\"), e.g. agent --host 192.168.1.10 --pin 3fa2-91bc-...\n"
               "       On the server pc itself, --pin-file <folder of the server>/server.crt also works.\n";
    return 2;
  }
  // this pc's own key, if it joined this server before (same pin)
  stored_key sk;
  bool have_key=load_key(keyfile,sk)&&same_pin(sk.pin,pin);
  if (have_key&&sk.id!=id) {
    if (id_given) {
      std::cerr<<"Error: this pc joined as "<<sk.id<<", not "<<id<<". Drop --id, or ask the teacher to\n"
                 "       revoke "<<sk.id<<"'s key and join again with --join-key.\n";
      return 2;
    }
    id=sk.id;                            // the key belongs to that id
  }
  if (!have_key&&joinkey.empty()) {
    std::cerr<<"Error: this pc has not joined the server yet. Run it once with --join-key <key>\n"
               "       (the join key is in the server window and the server log).\n";
    return 2;
  }
  std::string url=surl.empty() ? "wss://"+host+":"+port+"/agent" : surl;
  if (url.rfind("wss://",0)!=0) {std::cerr<<"Error: --server must start with wss://\n"; return 2;}
  {
    // host and port for the pin check, from the url: wss://host:port/...
    std::string rest=url.substr(6);
    rest=rest.substr(0,rest.find('/'));
    auto c=rest.rfind(':');
    host=c==std::string::npos?rest:rest.substr(0,c);
    port=c==std::string::npos?"443":rest.substr(c+1);
  }
#ifdef _WIN32
  if (const std::string why=no_control||no_web_setup?"":web_needs_admin(host);!why.empty()) {
    // after an update from the server or when started by itself it goes on: nobody is there to start it again
    const bool on=updater.updated()||background;
    std::cerr<<(on?"Warning: ":"Error: ")<<why<<".\n"
               "       Start the agent once as administrator (right-click, Run as administrator) while the\n"
               "       website filter is on. After that it needs no administrator rights.\n"
               "       --no-web-setup starts it without the website filter.\n";
    if (!on) {ix::uninitNetSystem(); return 3;}   // 3: a start script can ask for the rights
  }
#endif
  std::string pem,info;
  while (r) {
    pin_result pr=fetch_pinned_cert(host,std::atoi(port.c_str()),pin,pem,info);
    if (pr==pin_result::ok) break;
    std::cerr<<(pr==pin_result::mismatch?"Error: NOT connecting: ":"Waiting for the server: ")<<info<<'\n';
    for (int k=0;k<3;k++) if (updater.tick(false)) {ix::uninitNetSystem(); single.release(); Updater::again(argv); return 1;}
    for (int k=0;k<30&&r;k++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (!r) {ix::uninitNetSystem(); return 0;}
  std::cout<<"Server certificate matches the pin\n";
  ix::SocketTLSOptions tlso;
  tlso.caFile=pem;                       // trust this certificate and nothing else
  tlso.disable_hostname_validation=true; // it is pinned, the address may change (DHCP)
  ws.setTLSOptions(tlso);
  ws.setUrl(url);
  ws.setPingInterval(10);
  // live screen viewing: idle until the server sends {"type":"stream","on":true,...}
  Streamer streamer(
    [&ws](const std::string&s){ ws.sendBinary(s); },
    [&ws]()->size_t{ return (size_t)ws.bufferedAmount(); },
    [&ws](const std::string&s){ ws.send(s); });
  streamer.disabled=no_view;
  streamer.start();
  Remote remote(
    [&ws](const std::string&s){ ws.sendBinary(s); },
    [&ws](const std::string&s){ ws.send(s); });
  remote.disabled=no_view||no_remote;     // --no-view refuses every kind of viewing
  remote.no_input=no_control;
  remote.start();
  // the classroom lock: what the teacher wants, from any thread. without the server it ends by
  // itself after 5 minutes, so a server that is switched off leaves nobody locked out
  std::mutex lm;                         // guards the lock's beginning and end
  std::atomic<bool> locked{false};
  std::string lock_words;                // the teacher's, on the cover
  auto set_lock=[&](bool on,const std::string&text=std::string()) {           // "" when done, else why not
    std::lock_guard<std::mutex> l(lm);
    if (!on) {
      if (locked) std::cout<<"Unlocked\n";
      locked=false;
      lock_off();
      return std::string();
    }
    std::string why=lock_on(text);
    lock_words=text;
    if (why.empty()&&!locked) std::cout<<"The teacher locked this computer\n";
    locked=why.empty();
#ifdef __APPLE__
    if (locked) remote.reopen();         // an open view must leave the cover out
#endif
    return why;
  };
  // blocked programs: the server sends the whole list after signing in and when it changes
  Blocker blocker([&ws](const std::string&app,const std::string&why){
    ws.send(json{{"type","blocked"},{"app",app},{"why",why}}.dump(-1,' ',false,json::error_handler_t::replace));
  });
  blocker.start();
  Focus focus([&ws](const std::string&app,const std::string&why){
    ws.send(json{{"type","unfocused"},{"app",app},{"why",why}}.dump(-1,' ',false,json::error_handler_t::replace));
  });
  focus.start();
  // files from the teacher, into the downloads folder
  auto file_done=[&ws](const std::string&f,const std::string&why,const std::string&name){
    ws.send(json{{"type","file_done"},{"f",f},{"ok",why.empty()},{"why",why},{"name",name}}.dump(-1,' ',false,json::error_handler_t::replace));
  };
  Receiver receiver([&ws](const std::string&f,uint64_t at){ws.send(json{{"type","file_get"},{"f",f},{"at",at}}.dump());},file_done,desk_notify);
  // the file manager, with the student's rights
  Filer filer([&ws](const std::string&s){ws.send(s);},[&ws](const std::string&s){ws.sendBinary(s);},to_trash);
  // the server's own computer is left out: its agent is for trying things out, and the server does not start there by itself
  for (const std::string&a:{std::string("--background"),std::string("--pin"),pin}) rest.push_back(a);
  if (keyfile!=exe_dir()+"/agent.key") {rest.push_back("--key-file"); rest.push_back(keyfile);}
  Autostart autostart(no_control?"no-control":no_autostart?"no-autostart":host.rfind("127.",0)==0||host=="localhost"?"own":"",keyfile,rest);
  const std::string focus_no=focus_cannot();   // asked once: from the focus thread after this
#ifdef _WIN32
  WebSet webset(host,pin,no_control?"no-control":no_web_setup?"no-web-setup":"",[&ws](const json&a){ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));});
#endif
  // answers questions about this computer: programs, network, inventory (README "Looking closer")
  MicKeeper mics([&ws](const json&a){ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));});
  Looker looker([&ws](const json&a){ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));},host);
  Looker ai_looker([&ws](const json&a){ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));},host);      // reading many records may take seconds
  json health; std::mutex hm;               // temperature, battery and uptime, once a minute on its own thread
  std::atomic<bool> hend{false};
  std::thread hth([&]{for (int k=0;!hend;k++) {if (k%240==0) {json h; try {h=look_health();} catch (const std::exception&) {} std::lock_guard<std::mutex> l(hm); health=h;} std::this_thread::sleep_for(std::chrono::milliseconds(250));}});
  auto send_head=[&] {
    json a;
    uint64_t tot=0,av=0;
    if(remem(tot,av)) tot=0;
    a["type"]="head";
    a["id"]=id;
    a["os"]=osname;
    a["cpu_model"]=cp_ne();
    a["core"]=std::thread::hardware_concurrency();
    a["ram_tot_mb"]=tot/1024;
    a["ai"]=!no_control;                    // counts what AI tools used
    a["topo"]=!no_control;                  // its place in the network
    a["periph"]=true;                       // sound and microphones
    a["shot"]=true;                         // takes screenshots, or says why not
    a["thumb"]=true;                       // knows the card previews
    a["remote"]=Remote::supported()&&!remote.disabled;
    a["input"]=a["remote"]==true&&Remote::can_control()&&!remote.no_input;
    a["draw"]=a["remote"]==true&&draw_supported()&&!remote.no_input;
    {
      std::lock_guard<std::mutex> l(lm);
      a["locked"]=locked.load();            // knows the classroom lock
      if (locked) a["lock_text"]=lock_words;
    }
    a["block"]=!no_control;                 // closes blocked programs
    a["focus"]=no_control?"no-control":focus_no;   // "": can hide windows for focus mode
    if (const std::string mac=net_mac(host);!mac.empty()) a["mac"]=mac;   // for Wake on LAN
    a["fs"]=true;                           // has the file manager, or says why not
    a["files"]=true;                        // takes files, or says why not
    a["desk"]=!no_control;                  // has the student's page
    a["poll"]=!no_control;                  // which shows polls too
    a["work"]=!no_control;                  // and takes in assignments
    a["show"]=!no_control;                  // can show the teacher's screen, or says why not
    a["look"]=!no_control;                  // answers "look"
    a["autostart"]=true;                    // can be told to start by itself, or says why not
#ifdef _WIN32
    a["web_setup"]=webset.state();          // is it set up for the website filter
#endif
    a["build"]={{"sha",updater.sha()},{"os",CI_OS},{"arch",CI_ARCH},{"why",no_control?"no-control":updater.cannot()}};
    if (!updater.failed().empty()) {a["update_failed"]=updater.failed(); updater.told();}
    try {
      ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));
    } catch (const json::exception&e) {std::cerr<<"JSON ERROR: "<<e.what()<<'\n';}
  };
  // shutdown, crashes and administrator prompts, for the teacher's notifications
  const bad_end crash=last_bad_end();
  // the page on which the student writes to the teacher
  Page page([&ws](const std::string&s){ws.send(s);},[&ws](const std::string&s){ws.sendBinary(s);});
  Show show([&ws](const std::string&s){ws.send(s);});   // the teacher's screen
  auto tell_crash=[&ws,&crash] {if (crash.at) ws.send(json{{"type","event"},{"kind","crash"},{"what",crash.what},{"at",crash.at}}.dump());};
  // signing in (see README "Joining and keys"): the server says hello with a random nonce,
  // the agent answers with a signature, and metrics only count after "ok" / "welcome"
  std::mutex km;                         // guards sk, have_key, nonce
  std::string nonce;
  Events events([&ws,&authed](const std::string&kind,const std::string&what){
    if (authed) ws.send(json{{"type","event"},{"kind",kind},{"what",what}}.dump(-1,' ',false,json::error_handler_t::replace));
  });
  if (!have_key) sk={pin,id,""};
  const auto on_msg=[&](const ix::WebSocketMessagePtr& msg){
    switch (msg->type) {
      case ix::WebSocketMessageType::Open:
        std::cout<<"Connected, signing in...\n";
        break;
      case ix::WebSocketMessageType::Close: 
        authed=false;
        streamer.off();                  // connection lost: stop streaming at once
        remote.off();
        updater.lost();
        page.online(false);
        show.set(false);
        std::cout<<"Disconnected\n"; 
        break;
      case ix::WebSocketMessageType::Message: {
        if (msg->binary) {if (authed&&!no_control) {if (!msg->str.empty()&&msg->str[0]==shp::TAG) show.picture(msg->str); else if (!msg->str.empty()&&msg->str[0]=='U') updater.piece(msg->str); else receiver.piece(msg->str);} break;}   // only files
        json m=json::parse(msg->str,nullptr,false);
        if (m.is_discarded()||!m.is_object()) break;
        // check the type before reading: m.value("type","") throws if type is not a string
        std::string type=m.contains("type")&&m["type"].is_string()?m["type"].get<std::string>():std::string();
        std::lock_guard<std::mutex> lock(km);
        if (type=="hello") {
          nonce=m.value("nonce","");
          if (have_key) ws.send(json{{"type","auth"},{"id",id},{"sig",hmac_hex(sk.key,msg_auth(nonce,id))}}.dump());
          else ws.send(json{{"type","join"},{"id",id},{"proof",hmac_hex(norm_join_key(joinkey),msg_join(nonce,id))}}.dump());
        } else if (type=="welcome") {
          sk={pin,id,m.value("key","")};
          have_key=true;
          if (!save_key(keyfile,sk)) std::cerr<<"Error: joined, but cannot save the key to "<<keyfile<<"; the next start will fail\n";
          else std::cout<<"Joined. This pc's own key is saved in "<<keyfile<<" (--join-key is no longer needed)\n";
          authed=true; page.online(true);
          send_head();
          tell_crash();
        } else if (type=="ok") {
          authed=true; page.online(true);
          std::cout<<"Signed in as "<<id<<'\n';
          send_head();
          tell_crash();
        } else if (type=="rekey") {
          // save first, then confirm: until the server sees the confirmation it keeps the old key
          stored_key nk{pin,id,m.value("key","")};
          if (nk.key.empty()||!save_key(keyfile,nk)) {std::cerr<<"Error: cannot save the new key to "<<keyfile<<"; keeping the old one\n"; break;}
          sk=nk;
          ws.send(json{{"type","rekeyed"},{"sig",hmac_hex(sk.key,msg_rekey(nonce,id))}}.dump());
          autostart.keep_key();
          std::cout<<"Key rotated\n";
        } else if (type=="denied") {
          authed=false;
          std::string why=m.value("why","");
          if (why=="auth_failed"&&have_key&&!joinkey.empty()) {
            std::cerr<<"The saved key was refused; trying to join with the supplied join key\n";
            have_key=false;
            ws.send(json{{"type","join"},{"id",id},{"proof",hmac_hex(norm_join_key(joinkey),msg_join(nonce,id))}}.dump());
          } else {
            if (why=="auth_failed") std::cerr<<"Error: agent authentication failed. Check the saved key, or ask the teacher to revoke this ID and join again with the join key.\n";
            else if (why=="bad_join_key") std::cerr<<"Error: the join key is wrong. Copy it again from the server window.\n";
            else if (why=="already_joined") std::cerr<<"Error: "<<id<<" already joined. If this pc was reinstalled, ask the teacher to revoke "<<id<<"'s key, then join again.\n";
            else std::cerr<<"Error: the server refused this agent ("<<why<<")\n";
            refused=true;
            r=0;
          }
        } else if (type=="thumb") {
          if (authed) streamer.thumb(m.contains("fresh")&&m["fresh"]==true);
        } else if (type=="periph") {
          if (!authed) break;
          if (no_control) ws.send(json{{"type","periph_state"},{"mic",m.contains("mic")&&m["mic"]==true},{"why","no-control"}}.dump());
          else mics.set(m);
        } else if (type=="shot") {
          if (authed&&m.contains("n")&&m["n"].is_number_unsigned()) streamer.shot(m["n"].get<uint64_t>(),!(m.contains("tell")&&m["tell"]==false));
        } else if (type=="stream") {
          if (!authed) break;            // only a signed-in connection may start viewing
          streamer.handle(m);            // checks every field itself
        } else if (type=="remote"||type=="remote_ack"||type=="remote_key"||type=="remote_ctl"||type=="remote_in"||type=="remote_screen"||type=="remote_draw") {
          if (authed) remote.handle(type,m);
        } else if (type=="block") {
          if (!authed||no_control||!m.contains("apps")||!m["apps"].is_array()) break;
          std::vector<std::string> v;
          for (auto&x:m["apps"]) if (x.is_string()) v.push_back(x.get<std::string>());
          blocker.set(v);
        } else if (type=="focus") {
          if (!authed||no_control) break;
          Focus::rules f; f.on=m.contains("on")&&m["on"]==true;
          for (auto&[k,v]:{std::pair<const char*,std::vector<std::string>*>{"apps",&f.apps},{"sites",&f.sites}})
            if (m.contains(k)&&m[k].is_array()) for (auto&x:m[k]) if (x.is_string()) v->push_back(x.get<std::string>());
          if (m.contains("until")&&m["until"].is_number_integer()) f.until=m["until"].get<int64_t>();
          focus.set(std::move(f));
        } else if (type=="update") {
          if (!authed||no_control||!m.contains("sha")||!m["sha"].is_string()||!m.contains("size")||!m["size"].is_number_unsigned()) break;
          updater.begin(m["sha"].get<std::string>(),m["size"].get<uint64_t>());
        } else if (type=="show") {
          if (authed&&!no_control) show.set(m.contains("on")&&m["on"]==true);
        } else if (type=="desk") {
          if (authed&&!no_control) page.set(m);
#ifdef _WIN32
        } else if (type=="web_setup") {
          // where to is never the server's choice: always to this one, which is pinned
          if (authed) webset.run(m.contains("http")&&m["http"].is_number_unsigned()&&m["http"].get<uint64_t>()<65536?m["http"].get<int>():8081);
#endif
        } else if (type=="autostart") {
          if (!authed||!m.contains("on")||!m["on"].is_boolean()) break;
          json a=autostart.set(m["on"].get<bool>());
          a["type"]="autostart";
          ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));
        } else if (type=="ask_ack") {
          if (authed) page.ack(m);
        } else if (type=="restart") {
          if (authed&&!no_control) {fresh=true; r=0;}   // the helper has replaced this program
        } else if (type=="fs") {
          if (!authed||!m.contains("n")||!m["n"].is_number_unsigned()) break;
          if (no_control) ws.send(json{{"type","fs_ack"},{"n",m["n"]},{"ok",false},{"why","no-control"}}.dump());
          else filer.push(m);
        } else if (type=="files") {
          if (!authed||!m.contains("list")||!m["list"].is_array()) break;
          std::vector<Receiver::offer> v;
          auto is=[](const json&x,const char*k){return x.contains(k)&&x[k].is_string();};
          for (auto&x:m["list"]) if (x.is_object()&&is(x,"f")&&is(x,"name")&&is(x,"sha")&&x.contains("size")&&x["size"].is_number_unsigned())
            v.push_back({x["f"].get<std::string>(),x["name"].get<std::string>(),x["sha"].get<std::string>(),x["size"].get<uint64_t>(),is(x,"dir")?x["dir"].get<std::string>():std::string()});
          if (no_control) for (auto&o:v) file_done(o.id,"no-control","");
          else receiver.set(v);
        } else if (type=="look") {
          if (!authed||!m.contains("n")||!m["n"].is_number_unsigned()) break;
          if (no_control) ws.send(json{{"type","look_ack"},{"n",m["n"]},{"ok",false},{"why","no-control"}}.dump());
          else (m.contains("what")&&m["what"]=="ai"?ai_looker:looker).ask(m);
        } else if (type=="control") {
          // host control from the teacher (README "Host control"); only after signing in
          if (!authed||!m.contains("n")||!m["n"].is_number_unsigned()) break;
          std::string action=m.contains("action")&&m["action"].is_string()?m["action"].get<std::string>():std::string();
          std::string why;
          json list;
          if (no_control) why="no-control";
          else if (action=="programs") {      // to pick from in a block list: names only, no titles
            list=json::array();
            for (auto&p:open_apps()) if (list.size()<200) list.push_back({{"name",p.name.substr(0,200)},{"desc",p.desc.substr(0,200)}});
          }
          else if (action=="installed") {
            list=json::array();
            for (auto&p:installed_apps()) if (list.size()<600&&p.key.size()<=300) list.push_back({{"name",p.name.substr(0,200)},{"key",p.key}});
          }
          else if (action=="launch"||action=="quit"||action=="quit_force"||action=="app_check") {
            const std::string what=m.contains("text")&&m["text"].is_string()?m["text"].get<std::string>():std::string();
            list=json::array();                // the program it was about
            if (what.empty()||what.size()>300) why="bad name";
            else if (action=="app_check") {if (app_open(what)) list.push_back({{"name",what}});}
            else if (action=="launch") {
              std::string name; bool waits=false;
              why=launch_app(what,name,waits);
              if (!name.empty()) list.push_back({{"name",name.substr(0,200)},{"waits",waits}});
              std::cout<<"Start "<<(name.empty()?what:name)<<": "<<(why.empty()?"done":why)<<std::endl;
            } else {
              why=quit_app(what,action=="quit_force");
              std::cout<<(action=="quit"?"Close ":"End ")<<what<<(why.empty()?"":": "+why)<<std::endl;
            }
          }
          else if (action=="sound"||action=="sound_set") {
            const json b=json::parse(m.contains("text")&&m["text"].is_string()?m["text"].get<std::string>():std::string("{}"),nullptr,false);
            if (action=="sound_set") why=b.is_object()?sound_set(b):"bad request";
            std::string no; json st=sound_state(no); if (why.empty()) why=no;
            list=json::array({st});
          }
          else if (action=="bookmark") {
            const json b=json::parse(m.contains("text")&&m["text"].is_string()?m["text"].get<std::string>():std::string(),nullptr,false);
            list=json::array();
            if (!b.is_object()||!b.contains("kind")||!b["kind"].is_string()||!b.contains("what")||!b["what"].is_string()) why="bad bookmark";
            else {
              const mark_done d=run_mark(b["kind"].get<std::string>(),b["what"].get<std::string>());
              why=d.why; list.push_back({{"name",d.name},{"say",d.say},{"waits",d.waits},{"code",d.code}});
              std::cout<<"Bookmark: "<<b["what"].get<std::string>()<<(why.empty()?"":": "+why)<<std::endl;
            }
          }
          else if (action=="lock_on"||action=="lock_off") {
            const std::string text=m.contains("text")&&m["text"].is_string()?m["text"].get<std::string>():std::string();
            why=text.size()>4000?"bad message":set_lock(action=="lock_on",text);
          }
          else if (action=="shutdown"||action=="reboot") {
            std::cout<<(action=="reboot"?"Restarting":"Shutting down")<<" (asked for by the teacher)"<<std::endl;
            why=desk_power(action=="reboot");
            if (!why.empty()) std::cerr<<"Error: that did not work: "<<why<<'\n';
          }
          else if (action=="message"&&m.contains("text")&&m["text"].is_string()) {
            std::string text=m["text"].get<std::string>();
            if (text.empty()||text.size()>4000) why="bad message";
            else {
              std::cout<<"Message from the teacher: "<<text<<'\n';
              why=desk_message("ข้อความจากคุณครู / Message from your teacher",text);
            }
          } else why="unknown action";
          json a={{"type","control_ack"},{"n",m["n"]},{"ok",why.empty()}};
          if (!why.empty()) a["why"]=why;
          if (list.is_array()) a["programs"]=list;
          if (action=="lock_on"&&why.empty()) a["text"]=lock_has_text();
          ws.send(a.dump(-1,' ',false,json::error_handler_t::replace));
          // not asked for just now by a teacher who sees the answer, but after signing in
          if (m["n"]==0&&action=="lock_on"&&!why.empty()) ws.send(json{{"type","lock_state"},{"on",false},{"why",why}}.dump(-1,' ',false,json::error_handler_t::replace));
        }
        break;
      }
      case ix::WebSocketMessageType::Error: 
        std::cerr<<"An error has occur: "<<msg->errorInfo.reason<<'\n'; 
        break;
      default: break;
    }
  };
  // whatever one message sets off, the agent stays: the teacher hears that it did not work
  ws.setOnMessageCallback([&](const ix::WebSocketMessagePtr& msg){
    if (safe("A message from the server",[&]{on_msg(msg);})||msg->type!=ix::WebSocketMessageType::Message||msg->binary) return;
    const json m=json::parse(msg->str,nullptr,false);
    if (m.is_object()&&m.contains("type")&&m["type"]=="control"&&m.contains("n")&&m["n"].is_number_unsigned()) safe("The answer",[&]{ws.send(json{{"type","control_ack"},{"n",m["n"]},{"ok",false},{"why","failed"}}.dump());});
  });
  ws.start();
  events.start();
  col cor; int told=0; json said; auto sent=std::chrono::steady_clock::now(),said_at=sent;
  auto seen=std::chrono::steady_clock::now();   // the server, while locked or blocking
  while (r) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!r) break;
    safe("Receiving files",[&]{receiver.tick();});
    safe("The update",[&]{if (updater.tick(authed)) fresh=true;}); if (fresh) break;
    const auto now=std::chrono::steady_clock::now();
    if (authed||(!locked&&!blocker.on()&&!focus.on())) seen=now;
    else if (now-seen>std::chrono::minutes(5)) {
      std::cout<<"No server for 5 minutes\n";
      set_lock(false);
      blocker.set({});
      focus.set({});
    }
    if (locked&&!lock_is_on()) {          // ended by itself: once more, or tell the teacher
      std::string why;
      {
        std::lock_guard<std::mutex> l(lm);
        if (locked&&!lock_is_on()) {why=lock_on(lock_words); if (!why.empty()) locked=false;}
      }
      if (!why.empty()&&authed) ws.send(json{{"type","lock_state"},{"on",false},{"why",why}}.dump(-1,' ',false,json::error_handler_t::replace));
    }
    if (!authed) {told=0; said=json(); continue;}      // nothing counts before signing in
    // every 3 s, the average of that time. a screen or a file on its way goes first, but never for longer than 10 s
    if (told&&now-sent<std::chrono::milliseconds(told==1?900:2900)) continue;
    if (told&&ws.bufferedAmount()>sp::BACKLOG_BAD&&now-sent<std::chrono::seconds(10)) continue;
    told=std::min(told+1,3); sent=now;    // the first ones quickly: the computer has just come
    const stats rev=cor.st();
    auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); 
    json j; 
    j=rev;
    if (j.contains("cpu")&&j["cpu"].is_number()) streamer.cpu_pct=j["cpu"].get<double>();  // for the quality controller
    j["type"]="metrics"; j["id"]=id; j["os"]=osname; j["ts"]=ms;
    {std::lock_guard<std::mutex> l(hm); if (health.is_object()&&(health!=said||now-said_at>std::chrono::minutes(1))) {j["health"]=said=health; said_at=now;}}      // rarely another one
    try {
      std::string jd=j.dump(-1,' ',false,json::error_handler_t::replace);
      std::cout<<jd<<'\n';
      auto send_stau=ws.send(jd);
      if (!send_stau.success) std::cerr<<"WS: failed to send message "<<(send_stau.compressionError ? "compression error\n" : "Either agent is disconnected or socket error\n");
    } catch (const json::exception&e) {
      std::cerr<<"JSON error: "<<e.what()<<'\n';
    }
  }
  std::cerr<<"Stopping agent...\n";
  hend=true; hth.join();
  if (const std::string how=authed&&!fresh?pc_ending():"";!how.empty()) {
    ws.send(json{{"type","event"},{"kind",how},{"what",""}}.dump());
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
  }
  events.stop();
  streamer.off();
  streamer.stop();
  remote.stop();
  blocker.stop();
  focus.stop();
  ws.stop();
  set_lock(false);
  ix::uninitNetSystem();
  if (fresh) {single.release(); Updater::again(argv);}
  return refused?3:0;
}
