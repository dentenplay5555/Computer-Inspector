#include "api.hpp"
#include "auth.hpp"
#include "common/keys.hpp"
#include "common/tlspin.hpp"
#include <algorithm>
#include <fstream>
#include <set>
using json=nlohmann::json; namespace fs=std::filesystem;
namespace api {
namespace {
const arg ID={"id","string",true,"ID of the computer, as in \"computers\""};
const arg IDS={"ids","list",false,"IDs of the computers"},GROUP={"group","string",false,"ID of a group, as in \"groups\", instead of single computers"},ALL={"all","boolean",false,"every computer"};
std::vector<arg> on(std::vector<arg> v) {v.push_back(IDS); v.push_back(GROUP); v.push_back(ALL); return v;}
arg what(const char*n,const char*s) {return {n,"string",true,s};}
arg maybe(const char*n,const char*s) {return {n,"string",false,s};}
arg one(const char*n,const char*s,std::vector<std::string> v,bool need=true) {return {n,"string",need,s,std::move(v)};}
arg flag(const char*n,const char*s) {return {n,"boolean",true,s};}
arg num(const char*n,const char*s,bool need=false) {return {n,"integer",need,s};}
op with(op o,bool post,std::map<std::string,std::string> as={}) {o.post=post; o.as=std::move(as); return o;}
}
const std::vector<op>&ops() {
  static const std::vector<op> V={
    // ---- looking
    {"computers",READ,"/snapshot","Every computer with its state, load, address and system",{},nullptr,"machines"},
    {"alerts",READ,"/snapshot","What is wrong now: open alerts of computers and groups",{},nullptr,"alerts"},
    {"groups",READ,"/snapshot","Groups of computers",{},nullptr,"groups"},
    {"schedules",READ,"/snapshot","Planned shutdowns, restarts and other scheduled actions",{},nullptr,"schedules"},
    {"block-lists",READ,"/snapshot","Lists of blocked programs and websites, and whether they are on",{},nullptr,"blocklists"},
    {"focus-modes",READ,"/snapshot","Focus modes, and which are on",{},nullptr,"focus"},
    {"bookmarks",READ,"/snapshot","Saved commands that can be run with \"bookmark-run\"",{},nullptr,"marks"},
    {"history",READ,"/trend","CPU, memory, disk, network and temperature of one computer over time",{ID,one("range","how far back",{"1h","24h","7d","30d","90d"})},nullptr,"",false,{{"range","r"}}},
    {"timeline",READ,"/timeline","What happened, newest first: actions of people, computers going on and off, alerts",{maybe("pc","only this computer"),maybe("cat","only this category"),maybe("q","only entries with this text"),maybe("day","only this day, as 2026-12-24"),maybe("before","go on from \"next\" of the last answer")}},
    with({"processes",READ,"/look","Processes of one computer that use the most, measured now",{ID},{{"what","procs"}},"data"},true),
    with({"network-check",READ,"/look","Network diagnosis of one computer, measured now",{ID},{{"what","net"}},"data"},true),
    {"network-map",READ,"/network","Networks, gateways and Wi-Fi points that the computers use, and what failed together"},
    {"inventory",READ,"/inventory","Hardware and system of every computer",{},nullptr,"pcs"},
    with({"inventory-of",READ,"/inventory/get","Hardware, system and installed programs of one computer",{ID},nullptr,"data"},true),
    with({"inventory-find",READ,"/inventory/find","Which computers have a program",{what("q","part of the program's name"),maybe("group","only this group")}},true,{{"group","target"}}),
    {"software",READ,"/software","Programs that can be installed, and installations that run or are planned"},
    {"compliance",READ,"/comply","Required programs, and computers without them or with old versions",{},nullptr,"rules"},
    {"maintenance-advice",READ,"/wear","Computers that may need maintenance, with the readings behind it"},
    {"incidents",READ,"/incidents","Closed incidents. Open ones are in \"incidents-open\"",{},nullptr,"closed"},
    {"incidents-open",READ,"/snapshot","Incidents that are not resolved yet",{},nullptr,"incidents"},
    with({"incident",READ,"/incident/get","One incident with its notes",{what("incident","ID of the incident")},nullptr,"item"},true,{{"incident","id"}}),
    {"help-queue",READ,"/snapshot","Students who wait for help or are being helped",{},nullptr,"help"},
    {"services",READ,"/monitors","External services that the server checks, with uptime and scores"},
    {"service",READ,"/monitor","Uptime and response times of one external service",{what("service","ID of the service")},nullptr,"",false,{{"service","id"}}},
    {"ai-usage",READ,"/ai","Tokens that AI coding tools used, by computer, tool and model",{one("days","how many days",{"1","7","30","90"})}},
    {"class-sessions",READ,"/lessons","Class sessions and their numbers",{},nullptr,"lessons"},
    {"assignments",READ,"/works","Assignments and how many submitted",{},nullptr,"works"},
    with({"assignment",READ,"/work/get","One assignment with who submitted what",{what("assignment","ID of the assignment")},nullptr,"work"},true,{{"assignment","id"}}),
    {"polls",READ,"/polls","Polls and their results",{},nullptr,"polls"},
    with({"containers",READ,"/docker","Docker containers, images, volumes and networks of one computer",{ID}},true),
    with({"container-stats",READ,"/docker/stats","Processor, memory and network use of the containers of one computer",{ID}},true),
    with({"container-log",READ,"/docker/log","The last lines that a container wrote",{ID,what("container","ID of the container"),num("lines","how many lines, 500 if left out")}},true),
    with({"docker-jobs",READ,"/docker/jobs","Containers, images and Compose projects that are being made, with the state on each computer: wait, run, ok, fail, or ask (\"risks\" has to be allowed first)",{},json::object(),"jobs"},true),
    with({"system-services",READ,"/services","System services of one computer",{ID},nullptr,"list"},true),
    // ---- changing
    {"message",CHANGE,"/control","Shows a message on the screens of students",on({what("text","the message")}),{{"action","message"}}},
    {"lock",CHANGE,"/control","Locks screens until \"unlock\". Students cannot work meanwhile",on({maybe("text","text on the locked screen")}),{{"action","lock"}}},
    {"unlock",CHANGE,"/control","Unlocks screens",on({}),{{"action","unlock"}}},
    {"wake",CHANGE,"/wake","Turns computers on that are off (Wake on LAN)",on({})},
    {"maintenance",CHANGE,"/maint","Marks computers as under maintenance, which holds their alerts back, or ends that",{IDS,flag("on","true: under maintenance"),maybe("text","the reason")}},
    {"block-list-switch",CHANGE,"/blocklist/run","Turns a block list on or off",{what("list","ID of the list"),flag("on","true: blocked")},nullptr,"",false,{{"list","id"}}},
    {"focus-switch",CHANGE,"/focus/run","Starts or ends a focus mode, in which only chosen programs and websites work",{what("focus","ID of the focus mode"),flag("on","true: start"),num("minutes","ends by itself after this; 0: does not. Needed to start")},nullptr,"",false,{{"focus","id"},{"minutes","mins"}}},
    {"incident-new",CHANGE,"/incident","Writes down an incident",{what("title","a few words"),maybe("text","details"),IDS},nullptr,"item"},
    {"incident-update",CHANGE,"/incident/set","Changes the state or the owner of an incident, or adds a note",{what("incident","ID of the incident"),one("state","the new state",{"open","ack","work","done"},false),maybe("owner","account that takes care of it"),maybe("note","a note")},nullptr,"item",false,{{"incident","id"},{"state","st"}}},
    {"help-update",CHANGE,"/help/set","Changes the state of a request for help, or who takes care of it",{what("request","ID of the request"),one("state","the new state",{"wait","assigned","helping","done"},false),maybe("owner","account that helps"),maybe("note","a note")},nullptr,"item",false,{{"request","id"},{"state","st"}}},
    {"service-check",CHANGE,"/monitor/now","Checks an external service now",{what("service","ID of the service")},nullptr,"",false,{{"service","mid"}}},
    {"bookmark-run",DESTROY,"/bookmark/run","Runs a saved command on computers. It can do whatever the administrator who saved it chose",on({what("bookmark","ID of the bookmark")}),nullptr,"",false,{{"bookmark","id"}}},
    {"program-start",CHANGE,"/app","Starts an installed program on one computer",{ID,what("app","the program, as the dashboard's list names it")},{{"action","launch"}}},
    {"container-start",CHANGE,"/docker/do","Starts a container",{ID,what("container","ID of the container")},{{"what","start"}}},
    {"image-download",CHANGE,"/docker/make","Downloads a Docker image. How it goes is in \"docker-jobs\"",on({what("image","as in nginx:1.29")}),{{"kind","pull"}}},
    {"software-install",CHANGE,"/software/run","Installs a program from \"software\"",on({what("item","ID of the program"),maybe("date","later: the day, as 2026-12-24"),maybe("time","later: the time, as 18:30")}),{{"op","install"}}},
    // ---- people can lose work
    {"shutdown",DESTROY,"/control","Shuts computers down. Work that is not saved is lost",on({maybe("text","what the students read before")}),{{"action","shutdown"}}},
    {"restart",DESTROY,"/control","Restarts computers. Work that is not saved is lost",on({maybe("text","what the students read before")}),{{"action","reboot"}}},
    {"program-quit",DESTROY,"/app","Quits a program on one computer",{ID,what("app","the program"),{"force","boolean",false,"without asking about work that is not saved"}},{{"action","quit"}}},
    {"container-stop",DESTROY,"/docker/do","Stops a container",{ID,what("container","ID of the container")},{{"what","stop"}}},
    {"container-restart",DESTROY,"/docker/do","Restarts a container",{ID,what("container","ID of the container")},{{"what","restart"}}},
    {"container-create",DESTROY,"/docker/make","Creates and starts a container, which can take over a computer when more is allowed. How it goes is in \"docker-jobs\"",on({what("image","as in nginx:1.29"),maybe("name","name of the container"),maybe("command","instead of the image's own"),
      {"env","list",false,"environment variables, as NAME=value"},{"ports","list",false,"port here:port inside, as 8080:80. Only that computer reaches it, unless it starts with 0.0.0.0:"},{"volumes","list",false,"name:/path inside, or /folder/here:/path inside; :ro at the end: read only"},
      num("memory","at most this many MB"),maybe("cpus","at most this many processors, as 1.5"),one("restart","when it starts again by itself",{"no","on-failure","unless-stopped","always"},false),{"privileged","boolean",false,"full control of that computer"},{"hostnet","boolean",false,"uses that computer's network directly"},
      {"fresh","boolean",false,"downloads the image again"},{"risky","boolean",false,"allows privileged, hostnet and folders of that computer"}}),{{"kind","run"}}},
    {"container-delete",DESTROY,"/docker/do","Deletes a container, also one that runs",{ID,what("container","ID of the container"),{"volumes","boolean",false,"with its volumes, where its data is"}},{{"what","remove"}}},
    {"image-delete",DESTROY,"/docker/image/delete","Deletes a Docker image that no container uses",{ID,what("image","its name or ID")}},
    {"compose-up",DESTROY,"/docker/make","Starts a Compose project, or changes it to a new file. How it goes is in \"docker-jobs\"",on({what("project","small letters, digits, - and _"),what("yaml","the whole compose.yaml"),{"risky","boolean",false,"allows what \"docker-jobs\" lists as risks"}}),{{"kind","up"}}},
    {"compose-down",DESTROY,"/docker/make","Stops a Compose project and deletes its containers",on({what("project","name of the project"),{"volumes","boolean",false,"with its volumes, where its data is"}}),{{"kind","down"}}},
    {"system-service",DESTROY,"/service","Starts, stops or restarts a system service of one computer",{ID,what("service","name of the service"),one("action","what to do",{"start","stop","restart"})},nullptr,"",false,{{"action","what"}}},
    {"software-remove",DESTROY,"/software/run","Uninstalls a program from \"software\"",on({what("item","ID of the program")}),{{"op","remove"}}},
    {"schedule-delete",DESTROY,"/schedule/delete","Deletes a schedule",{what("schedule","ID of the schedule")},nullptr,"",false,{{"schedule","id"}}},
    {"computer-remove",DESTROY,"/forget","Removes a computer from the dashboard with its history",{ID}},
  };
  return V;
}
const op*find(const std::string&n) {for (auto&o:ops()) if (n==o.name) return &o; return nullptr;}
json say(const op&o,int role) {
  json a=json::array();
  for (auto&x:o.args) {json y={{"name",x.name},{"type",x.type},{"need",x.need},{"about",x.say}}; if (!x.one.empty()) y["one"]=x.one; a.push_back(y);}
  return {{"name",o.name},{"kind",o.k==READ?"read":o.k==CHANGE?"change":"destroy"},{"method",o.k==READ?"GET":"POST"},{"role",role_name(role)},{"about",o.say},{"args",a}};
}
static std::string enc(const std::string&s) {
  static const char*H="0123456789ABCDEF"; std::string o;
  for (unsigned char c:s) if (std::isalnum(c)||c=='-'||c=='_'||c=='.') o+=(char)c; else {o+='%'; o+=H[c>>4]; o+=H[c&15];}
  return o;
}
std::string inner(const op&o,const json&in,std::string&path,json&body) {
  body=o.fixed.is_null()?json::object():o.fixed; path=o.path; std::string q; std::set<std::string> known; bool to=false,pick=false;
  for (auto&a:o.args) {
    const std::string n=a.name; known.insert(n); const bool aim=n=="ids"||n=="group"||n=="all"; pick|=n=="all";
    if (!in.contains(n)||in[n].is_null()) {if (a.need) return "needs \""+n+"\""; continue;}
    const json&v=in[n]; const std::string t=a.type;
    if (!(t=="string"?v.is_string():t=="integer"?v.is_number_integer():t=="boolean"?v.is_boolean():v.is_array()&&v.size()<=1000&&std::all_of(v.begin(),v.end(),[](const json&x){return x.is_string();}))) return "\""+n+"\" must be of type "+t;
    if (a.need&&t=="string"&&v.get<std::string>().empty()) return "needs \""+n+"\"";
    if (!a.one.empty()&&std::find(a.one.begin(),a.one.end(),v.get<std::string>())==a.one.end()) {std::string s; for (auto&x:a.one) s+=(s.empty()?"":", ")+x; return "\""+n+"\" must be one of "+s;}
    if (aim&&(n=="ids"?!v.empty():n=="all"?v==true:!v.get<std::string>().empty())) {if (to) return "only one of \"ids\", \"group\" and \"all\""; to=true;}
    const auto as=o.as.find(n); const std::string k=as==o.as.end()?n:as->second;
    if (o.get()) q+=(q.empty()?"?":"&")+k+"="+enc(v.is_string()?v.get<std::string>():v.dump()); else body[k]=v;
  }
  for (auto&[k,v]:in.items()) if (!known.count(k)) return "unknown \""+k+"\"";
  if (pick&&!to) return "needs \"ids\", \"group\" or \"all\"";      // never everybody because something was left out
  if (std::string(o.name)=="inventory-find"&&body.contains("target")) body["kind"]="group";
  path+=q; return "";
}

static std::string sha(const std::string&s) {return fp_sha256((const unsigned char*)s.data(),s.size());}
void keys::open(const fs::path&f) {
  std::lock_guard<std::mutex> l(mu_); file_=f; std::ifstream i(f,std::ios::binary); const json j=i?json::parse(i,nullptr,false):json(); if (!j.is_object()||!j.contains("keys")||!j["keys"].is_array()) return;
  for (auto&x:j["keys"]) {
    auto s=[&](const char*k){return x.is_object()&&x.contains(k)&&x[k].is_string()?x[k].get<std::string>():std::string();}; auto n=[&](const char*k){return x.is_object()&&x.contains(k)&&x[k].is_number_integer()?x[k].get<int64_t>():0;};
    key k{s("id"),s("name"),s("hash"),s("by"),s("ip"),role_of(s("role")),(int)n("may"),n("made"),n("until"),n("last")};
    if (!k.id.empty()&&k.hash.size()==64&&k.role&&k.may>=READ&&k.may<=DESTROY) v_[k.id]=k;
  }
}
bool keys::save() {
  json a=json::array(); for (auto&[i,k]:v_) a.push_back({{"id",k.id},{"name",k.name},{"hash",k.hash},{"by",k.by},{"ip",k.ip},{"role",role_name(k.role)},{"may",k.may},{"made",k.made},{"until",k.until},{"last",k.last}});
  return write_secret_file(file_.string(),json{{"keys",a}}.dump(1)+"\n");
}
std::string keys::add(key k,std::string&token) {
  std::lock_guard<std::mutex> l(mu_); if (k.name.empty()) return "name"; for (auto&[i,x]:v_) if (x.name==k.name) return "exists"; if (v_.size()>=50) return "full";
  const std::string r=rand_hex(24); k.id=rand_hex(4); if (r.size()!=48||k.id.empty()||v_.count(k.id)) return "cannot save"; k.hash=sha("ci_"+r);
  v_[k.id]=k; if (!save()) {v_.erase(k.id); return "cannot save";} token="ci_"+r; return "";
}
bool keys::drop(const std::string&id,key&was) {std::lock_guard<std::mutex> l(mu_); auto i=v_.find(id); if (i==v_.end()) return false; was=i->second; v_.erase(i); rate_.erase(id); if (!save()) dirty_=true; return true;}
std::vector<keys::key> keys::all() const {std::lock_guard<std::mutex> l(mu_); std::vector<key> o; for (auto&[i,k]:v_) o.push_back(k); return o;}
bool keys::use(const std::string&t,const std::string&ip,int64_t now,key&k,std::string&why) {
  why="key"; if (t.size()!=51) return false; const std::string h=sha(t); std::lock_guard<std::mutex> l(mu_);
  for (auto&[i,x]:v_) if (x.hash==h) {
    if (x.until&&now>x.until) {why="over"; return false;}
    rate&r=rate_[i]; r.left=std::min(100.0,r.left+(double)std::max<int64_t>(0,now-r.at)/100.0); r.at=now; if (r.left<1) {why="many"; return false;} r.left-=1;
    dirty_=true; x.last=now; x.ip=ip; k=x; why.clear(); return true;
  }
  return false;
}
bool keys::strike(const std::string&ip,int64_t now) {std::lock_guard<std::mutex> l(mu_); if (bad_.size()>1000) bad_.clear(); int64_t&t=bad_[ip]; if (t&&now-t<60000) return false; t=now; return true;}
void keys::flush(int64_t now,bool force) {std::lock_guard<std::mutex> l(mu_); if (dirty_&&!file_.empty()&&(force||now-saved_>300000)) {saved_=now; if (save()) dirty_=false;}}
}
