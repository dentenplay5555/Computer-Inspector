// helper (README "The helper"): does what needs full rights on this pc, for administrators at
// the dashboard. it runs as a service, as the system (windows) or root, and has its own
// connection and its own key: nothing goes through the agent, which belongs to the student.
//   helper --host 192.168.1.20 --pin 3fa2-... [--id PC-1]      setup/helper.ps1, helper.sh
// the first time it needs the join key, in a file beside it that it deletes: helper.join
//   --foreground    on windows: not as a service, for trying things out
#include "shells.hpp"
#include "service.hpp"
#include "install.hpp"
#include "docker.hpp"
#include "docker_make.hpp"
#include "periph.hpp"
#include "agent/json.hpp"
#include "agent/keystore.hpp"
#include "agent/pin.hpp"
#include "agent/receive.hpp"
#include "common/filer.hpp"
#include "common/safe.hpp"
#include "common/updater.hpp"
#include "common/build_mark.hpp"
#include "common/exedir.hpp"
#include "common/helper_proto.hpp"
#include "common/keys.hpp"
#include "common/tlspin.hpp"
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <unistd.h>
#endif
using json=nlohmann::json;

static std::atomic<bool> run{true};
static std::string host="127.0.0.1",port="8080",pin,id,keyfile,joinfile;
static int result=0;
static std::atomic<bool> fresh{false};       // start again, as the new program (README "Updates")

static std::unique_ptr<Shells> shells;       // the open terminals
static std::string dump(const json&j) {return j.dump(-1,' ',false,json::error_handler_t::replace);}

// the services and containers of this pc, through the same queue as the files
static json services(const std::string&op,const json&m) {
  if (op.rfind("docker",0)==0) return docker_op(op,m);
  if (op.rfind("term",0)==0) return shells->op(op,m);
  auto str=[&](const char*k){return m.contains(k)&&m[k].is_string()?m[k].get<std::string>():std::string();};
  std::string why;
  if (op=="services") {
    json l=json::array();
    for (auto&x:service_list(why)) {
      l.push_back({{"id",x.id},{"name",x.name},{"state",x.state},{"start",x.start}});
      if (x.keep) l.back()["keep"]=true;
    }
    return why.empty()?json{{"ok",true},{"list",l}}:json{{"ok",false},{"why",why}};
  }
  static const std::vector<std::string> can={"start","stop","restart","auto","manual","off"};
  const std::string what=str("what");
  if (op!="service"||std::find(can.begin(),can.end(),what)==can.end()) why="unknown action";
  else why=service_do(str("service"),what);
  std::cout<<"Service "<<str("service")<<": "<<what<<(why.empty()?"":" did not work: "+why)<<std::endl;
  return why.empty()?json{{"ok",true}}:json{{"ok",false},{"why",why}};
}

static std::string now_sha;                  // of the program that is running
static std::string read_join() {
  std::ifstream f(joinfile);
  std::string s; std::getline(f,s);
  while (!s.empty()&&(s.back()=='\r'||s.back()==' ')) s.pop_back();
  return s;
}
// the agent, when an administrator has put it beside the helper: the student cannot change it there
static std::filesystem::path agent_file() {
#ifdef _WIN32
  return Updater::self().parent_path()/"agent.exe";
#else
  return Updater::self().parent_path()/"agent";
#endif
}
static void work() {
  std::string pem,info;
  ix::WebSocket ws;
  Updater updater([&ws](uint64_t at){ws.send(dump({{"type","update_get"},{"at",at}}));},
    [&ws](const std::string&why){
      // "self": false when it was the agent's program: this one goes on
      const bool me=Updater::sha_of(Updater::self())!=now_sha;
      ws.send(dump({{"type","update_done"},{"ok",why.empty()},{"why",why}}));
      if (why.empty()&&me) {std::this_thread::sleep_for(std::chrono::milliseconds(500)); fresh=true; run=false;}
    });
  if (!updater.start()) {fresh=true; return;}
  now_sha=updater.sha();
  {std::error_code e; auto old=agent_file(); old+=".old"; std::filesystem::remove(old,e);}   // from its last update, not in use any more
  while (run) {
    const pin_result pr=fetch_pinned_cert(host,std::atoi(port.c_str()),pin,pem,info);
    if (pr==pin_result::ok) break;
    std::cerr<<(pr==pin_result::mismatch?"NOT connecting: ":"Waiting for the server: ")<<info<<std::endl;
    for (int k=0;k<5;k++) if (updater.tick(false)) {fresh=true; return;}
    for (int k=0;k<50&&run;k++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (!run) return;
  stored_key sk;
  bool have=load_key(keyfile,sk)&&same_pin(sk.pin,pin);
  if (have) id=sk.id;
  const std::string sid=hp::key_id(id);      // never the same as an agent's
  ix::SocketTLSOptions tl; tl.caFile=pem; tl.disable_hostname_validation=true;   // pinned
  ws.setTLSOptions(tl); ws.setUrl("wss://"+host+":"+port+"/agent"); ws.setPingInterval(10);
  shells=std::make_unique<Shells>([&ws](const std::string&x){ws.send(x);},[&ws](const std::string&x){ws.sendBinary(x);});
  // files, with all rights: deleting is for good, and files only go where the dashboard says
  Filer filer([&ws](const std::string&s){ws.send(s);},[&ws](const std::string&s){ws.sendBinary(s);},nullptr,services);
  Receiver receiver([&ws](const std::string&f,uint64_t at){ws.send(dump({{"type","file_get"},{"f",f},{"at",at}}));},
    [&ws](const std::string&f,const std::string&why,const std::string&name){ws.send(dump({{"type","file_done"},{"f",f},{"ok",why.empty()},{"why",why},{"name",name}}));});
  Installer inst([&ws](const std::string&job,uint64_t at){ws.send(dump({{"type","sw_get"},{"job",job},{"at",at}}));},
    [&ws](const std::string&job,const std::string&why,const std::string&note){ws.send(dump({{"type","sw_done"},{"job",job},{"ok",why.empty()},{"why",why},{"note",note}}));});
  DockerMaker maker([&ws](const json&m){ws.send(dump(m));});
  std::string nonce; std::atomic<bool> authed{false},docked{false};
  const auto on_msg=[&](const ix::WebSocketMessagePtr&msg){
    if (msg->type==ix::WebSocketMessageType::Close||msg->type==ix::WebSocketMessageType::Error) {
      if (authed) std::cout<<"Disconnected"<<std::endl;
      authed=false; updater.lost(); shells->lost();
      return;
    }
    if (msg->type!=ix::WebSocketMessageType::Message) return;
    if (msg->binary) {                       // what was typed
      std::string t,d;
      if (authed&&!msg->str.empty()&&msg->str[0]=='U') updater.piece(msg->str);
      else if (authed&&!msg->str.empty()&&msg->str[0]=='F') receiver.piece(msg->str);
      else if (authed&&!msg->str.empty()&&msg->str[0]=='I') inst.piece(msg->str);
      else if (authed&&hp::unpack(msg->str,t,d)) shells->type(t,d);
      return;
    }
    const json m=json::parse(msg->str,nullptr,false);
    if (!m.is_object()) return;
    auto str=[&](const char*k){return m.contains(k)&&m[k].is_string()?m[k].get<std::string>():std::string();};
    auto num=[&](const char*k){return m.contains(k)&&m[k].is_number_integer()?m[k].get<int>():0;};
    const std::string type=str("type"),t=str("t");
    auto join=[&]{
      const std::string k=read_join();
      if (k.empty()) return false;
      ws.send(dump({{"type","join"},{"role","helper"},{"id",id},{"proof",hmac_hex(norm_join_key(k),msg_join(nonce,sid))}}));
      return true;
    };
    if (type=="hello") {
      nonce=str("nonce");
      if (have) ws.send(dump({{"type","auth"},{"role","helper"},{"id",id},{"sig",hmac_hex(sk.key,msg_auth(nonce,sid))}}));
      else if (!join()) {std::cerr<<"This PC has not joined yet, and there is no join key in "<<joinfile<<std::endl; result=2; run=false;}
    } else if (type=="welcome"||type=="ok") {
      if (type=="welcome") {
        sk={pin,id,str("key")};
        if (!save_key(keyfile,sk)) std::cerr<<"The key could not be saved to "<<keyfile<<"; the next start will fail"<<std::endl;
        have=true;
      }
      std::error_code ec; std::filesystem::remove(joinfile,ec);
      authed=true;
      std::cout<<"Signed in as the helper of "<<id<<std::endl;
      json can={{"type","can"},{"files",true},{"services",true},{"install",true},{"periph",true},{"terms",true},{"docker",docked=docker_here()},{"docker_make",true},{"build",{{"sha",updater.sha()},{"os",CI_OS},{"arch",CI_ARCH},{"why",updater.cannot()}}}};
      if (const std::string a=Updater::sha_of(agent_file());!a.empty()) can["agent"]=a;
      if (!updater.failed().empty()) {can["update_failed"]=updater.failed(); updater.told();}
      ws.send(dump(can)); maker.known();
    } else if (type=="rekey") {
      const stored_key nk{pin,id,str("key")};
      if (nk.key.empty()||!save_key(keyfile,nk)) return;
      sk=nk;
      ws.send(dump({{"type","rekeyed"},{"sig",hmac_hex(sk.key,msg_rekey(nonce,sid))}}));
    } else if (type=="denied") {
      authed=false;
      // set up again while the server still knew, or no longer knew, the old key
      if (str("why")=="auth_failed"&&have) {have=false; if (join()) return;}
      std::cerr<<"The server refused this helper ("<<str("why")<<")."<<(str("why")=="already_joined"?" Revoke the key of "+id+" in the dashboard, then set the helper and the agent up again.":"")<<std::endl;
      result=3; run=false;
    } else if (!authed) return;
    else if (type=="update") {
      const bool a=m.contains("agent")&&m["agent"]==true;
      if (m.contains("size")&&m["size"].is_number_unsigned()) updater.begin(str("sha"),m["size"].get<uint64_t>(),a?agent_file():std::filesystem::path());
    }
    else if (type=="sw") {
      const uint64_t n=m.contains("size")&&m["size"].is_number_unsigned()?m["size"].get<uint64_t>():0;
      inst.order({str("job"),str("op"),str("kind"),str("what"),str("file"),str("sha"),str("args"),n});
    }
    else if (type=="periph") {
      auto on=[&](const char*k){return !m.contains(k)||m[k]!=false;};
      json r; try {r=periph_apply(on("cam"),on("mic"),on("usb"));} catch (const std::exception&) {r={{"cam",{{"on",on("cam")},{"why","failed"}}},{"mic",{{"on",on("mic")},{"why","failed"}}},{"usb",{{"on",on("usb")},{"why","failed"}}}};}
      std::cout<<"Devices: camera "<<(on("cam")?"on":"off")<<", microphone "<<(on("mic")?"on":"off")<<", USB storage "<<(on("usb")?"on":"off")<<std::endl;
      r["type"]="periph_state"; ws.send(dump(r));
    }
    else if (type=="docker_make") maker.push(m);
    else if (type=="fs") {if (m.contains("n")&&m["n"].is_number_unsigned()) filer.push(m);}
    else if (type=="files") {
      std::vector<Receiver::offer> v;
      auto s=[](const json&x,const char*k){return x.contains(k)&&x[k].is_string()?x[k].get<std::string>():std::string();};
      if (m.contains("list")&&m["list"].is_array()) for (auto&x:m["list"])
        if (x.is_object()&&x.contains("size")&&x["size"].is_number_unsigned()) v.push_back({s(x,"f"),s(x,"name"),s(x,"sha"),x["size"].get<uint64_t>(),s(x,"dir")});
      receiver.set(v);
    }
    else if (type=="accounts") {
      json a=json::array();
      for (auto&x:term_accounts()) a.push_back({{"name",x.name},{"admin",x.admin},{"here",x.here}});
      ws.send(dump({{"type","accounts"},{"t",t},{"list",a}}));
    }
    else if (type=="term_open") shells->open(t,str("account"),num("cols"),num("rows"),str("by"),m.contains("keep")&&m["keep"]==true);
    else if (type=="term_attach") shells->attach(t,str("s"),str("by"),num("cols"),num("rows"));
    else if (type=="term_size") shells->size(t,num("cols"),num("rows"));
    else if (type=="term_ack") shells->ack(t,(uint64_t)std::max(num("n"),0));
    else if (type=="term_leave") shells->leave(t,false);
    else if (type=="term_close") shells->leave(t,true);
  };
  ws.setOnMessageCallback([&](const ix::WebSocketMessagePtr&msg){safe("A message from the server",[&]{on_msg(msg);});});
  ws.start();
  for (int i=1;run;i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    if (i%5==0) safe("The update",[&]{if (updater.tick(authed)) fresh=true;});
    if (fresh) break;
    // docker may be started later, or installed
    if (i%150==0) shells->tick();
    if (i%150==0&&authed) if (const bool d=docker_here();d!=docked) {docked=d; ws.send(dump({{"type","docker"},{"on",d}}));}
  }
  shells->stop();
  ws.stop();
}

#ifdef _WIN32
static wchar_t NAME[]=L"ComputerInspectorHelper";
static SERVICE_STATUS_HANDLE sh;
static void say(DWORD state) {
  SERVICE_STATUS st{};
  st.dwServiceType=SERVICE_WIN32_OWN_PROCESS; st.dwCurrentState=state;
  st.dwControlsAccepted=state==SERVICE_RUNNING?SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_SHUTDOWN:0;
  st.dwWaitHint=state==SERVICE_STOP_PENDING?10000:0;
  if (state==SERVICE_STOPPED&&result) {st.dwWin32ExitCode=ERROR_SERVICE_SPECIFIC_ERROR; st.dwServiceSpecificExitCode=(DWORD)result;}
  SetServiceStatus(sh,&st);
}
static DWORD WINAPI on_control(DWORD c,DWORD,void*,void*) {
  if (c==SERVICE_CONTROL_STOP||c==SERVICE_CONTROL_SHUTDOWN) {say(SERVICE_STOP_PENDING); run=false; return NO_ERROR;}
  return c==SERVICE_CONTROL_INTERROGATE?NO_ERROR:ERROR_CALL_NOT_IMPLEMENTED;
}
static void WINAPI service(DWORD,wchar_t**) {
  sh=RegisterServiceCtrlHandlerExW(NAME,on_control,nullptr);
  if (!sh) return;
  say(SERVICE_RUNNING);
  work();
  if (fresh) ExitProcess(1);                 // without "stopped" it counts as a crash: windows starts it again after 5 seconds
  say(SERVICE_STOPPED);
}
#endif
static void on_signal(int) {run=false;}

int main(int argc,char**argv) {
  if (argc==2&&std::string(argv[1])=="--build-info") {std::cout<<CI_MARK("helper")<<std::endl; return 0;}
  bool front=false;
  keyfile=exe_dir()+"/helper.key"; joinfile=exe_dir()+"/helper.join";
  for (int i=1;i<argc;i++) {
    const std::string a=argv[i];
    if (a=="--host"&&i+1<argc) host=argv[++i];
    else if (a=="--port"&&i+1<argc) port=argv[++i];
    else if (a=="--pin"&&i+1<argc) pin=argv[++i];
    else if (a=="--id"&&i+1<argc) id=argv[++i];
    else if (a=="--key-file"&&i+1<argc) keyfile=argv[++i];
    else if (a=="--join-file"&&i+1<argc) joinfile=argv[++i];
    else if (a=="--foreground") front=true;
  }
  ix::initNetSystem();
  if (id.empty()) {char b[256]=""; gethostname(b,sizeof b-1); id=b;}    // as the agent does
  if (pin.empty()||id.empty()) {std::cerr<<"Usage: helper --host <server> --pin <pin> [--id <computer>]\nsetup/helper.ps1 and setup/helper.sh install it.\n"; return 2;}
  if (!tls_global_init()) return 1;
#ifdef _WIN32
  if (!front) {
    SERVICE_TABLE_ENTRYW t[]={{NAME,service},{nullptr,nullptr}};
    if (!StartServiceCtrlDispatcherW(t)) {std::cerr<<"This runs as a service: see setup\\helper.ps1, or use --foreground\n"; return 1;}
    return 0;
  }
#else
  (void)front;
  std::signal(SIGPIPE,SIG_IGN); std::signal(SIGHUP,on_signal);
#endif
  std::signal(SIGINT,on_signal); std::signal(SIGTERM,on_signal);
  work();
  ix::uninitNetSystem();
  if (fresh) Updater::again(argv);
  return result;
}
