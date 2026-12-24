#include "aiuse.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
using json=nlohmann::json; namespace fs=std::filesystem;
namespace {
std::string env(const char*k) {const char*v=std::getenv(k); return v?v:"";}
const json&at(const json&j,const char*k) {static const json none; return j.is_object()&&j.contains(k)?j[k]:none;}
std::string str(const json&j,const char*k) {const json&x=at(j,k); return x.is_string()?x.get<std::string>():"";}
int64_t num(const json&j,const char*k) {const json&x=at(j,k); return x.is_number()?(int64_t)std::clamp(x.get<double>(),0.0,1e15):0;}
std::string day_of(time_t t) {
  std::tm r{};
#ifdef _WIN32
  localtime_s(&r,&t);
#else
  localtime_r(&t,&r);
#endif
  char b[16]; strftime(b,sizeof b,"%Y-%m-%d",&r); return b;
}
// "2026-12-24T07:31:02.123Z" -> the day here
std::string day_of(const std::string&s) {
  int y,m,d,h,mi,se; if (std::sscanf(s.c_str(),"%d-%d-%dT%d:%d:%d",&y,&m,&d,&h,&mi,&se)!=6||y<2000||y>2200||m<1||m>12) return "";
  const int yy=m<=2?y-1:y,era=yy/400,yoe=yy-era*400,doy=(153*(m+(m>2?-3:9))+2)/5+d-1; const int64_t days=(int64_t)era*146097+yoe*365+yoe/4-yoe/100+doy-719468;
  return day_of((time_t)(days*86400+h*3600+mi*60+se));
}
uint64_t hash(const std::string&s) {uint64_t h=1469598103934665603ull; for (unsigned char c:s) {h^=c; h*=1099511628211ull;} return h;}
// sqlite as the system has it. nothing is linked, and without it opencode's newer records are left out
struct sql {
  void*lib=nullptr,*db=nullptr; int (*open)(const char*,void**,int,const char*)=nullptr,(*prep)(void*,const char*,int,void**,const char**)=nullptr,(*step)(void*)=nullptr,(*fin)(void*)=nullptr,(*shut)(void*)=nullptr,(*busy)(void*,int)=nullptr; const unsigned char*(*text)(void*,int)=nullptr;
  template<class T> bool get(T&f,const char*n) {
#ifdef _WIN32
    f=(T)(void*)GetProcAddress((HMODULE)lib,n);
#else
    f=(T)dlsym(lib,n);
#endif
    return f!=nullptr;
  }
  explicit sql(const fs::path&p) {
#ifdef _WIN32
    lib=(void*)LoadLibraryExW(L"winsqlite3.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
    for (auto n:{"/usr/lib/libsqlite3.dylib","libsqlite3.so.0"}) if (!lib) lib=dlopen(n,RTLD_NOW|RTLD_LOCAL);
#endif
    if (!lib||!get(open,"sqlite3_open_v2")||!get(prep,"sqlite3_prepare_v2")||!get(step,"sqlite3_step")||!get(fin,"sqlite3_finalize")||!get(shut,"sqlite3_close")||!get(busy,"sqlite3_busy_timeout")||!get(text,"sqlite3_column_text")) return;
    if (open(p.u8string().c_str(),&db,1,nullptr)!=0) {if (db) shut(db); db=nullptr; return;}      // 1: read only
    busy(db,2000);
  }
  ~sql() {if (db) shut(db);}                                // the library stays: others may use it
};
}
AiUse::AiUse(fs::path home):home_(std::move(home)) {}
bool AiUse::fresh(const fs::path&p,file*&f) {
  std::error_code e; const auto t=fs::last_write_time(p,e); if (e) return false; const uint64_t n=fs::file_size(p,e); if (e) return false;
  if (fs::file_time_type::clock::now()-t>std::chrono::hours(24*(DAYS+1))) return false;
  f=&files_[p.u8string()]; if (f->time==t&&f->size==n) return false; f->time=t; f->size=n; return true;
}
template<class F> void AiUse::each(const fs::path&dir,const std::string&ext,F&&f) {
  std::error_code e; size_t n=0;
  for (fs::recursive_directory_iterator i(dir,fs::directory_options::skip_permission_denied,e),end;!e&&i!=end&&n<50000;i.increment(e)) {
    std::error_code x; if (i.depth()>8) i.disable_recursion_pending(); if (i->path().extension()==ext&&i->is_regular_file(x)) {n++; f(i->path());}
  }
}
void AiUse::one(const std::string&tool,const std::string&id,std::string model,const std::string&day,use u) {
  if (day.empty()||day<first_||day>"2200") return;
  if (!id.empty()) {
    use&was=seen_[hash(tool+"|"+id)]; use d; bool any=false;
    for (int k=0;k<5;k++) {d[k]=std::max<int64_t>(0,u[k]-was[k]); was[k]=std::max(was[k],u[k]); any|=d[k]>0;} if (!any) return; u=d;
  } else if (!(u[1]+u[2]+u[3]+u[4])) return;
  if (model.empty()) model="?"; if (model.size()>80) model.resize(80);
  auto&m=sum_[tool][day]; if (m.size()>=20&&!m.count(model)) model="?"; use&s=m[model]; for (int k=0;k<5;k++) s[k]+=u[k];
}
void AiUse::line(const std::string&tool,const std::string&l,file&f) {
  // only the few lines with counts are read at all
  const bool codex=tool=="codex";
  if (l.find(codex?"token_count":tool=="claude"?"\"usage\"":tool=="qwen"?"\"usageMetadata\"":tool=="copilot"?"session.usage_record":"\"tokens\"")==std::string::npos&&!(codex&&l.find("turn_context")!=std::string::npos)) return;
  const json j=json::parse(l,nullptr,false); if (!j.is_object()) return; const std::string type=str(j,"type"),day=day_of(str(j,"timestamp"));
  if (tool=="claude") {
    const json&m=at(j,"message"),&u=at(m,"usage"); if (type!="assistant"||!u.is_object()||str(m,"model")=="<synthetic>") return;
    const std::string id=str(m,"id"); one(tool,id.empty()?str(j,"uuid"):id,str(m,"model"),day,{1,num(u,"input_tokens"),num(u,"output_tokens"),num(u,"cache_read_input_tokens"),num(u,"cache_creation_input_tokens")});
  } else if (codex) {
    const json&p=at(j,"payload"); if (type=="turn_context") {if (const std::string m=str(p,"model");!m.empty()) f.model=m; return;}
    if (type!="event_msg"||str(p,"type")!="token_count") return;
    if (const json&r=at(at(p,"rate_limits"),"primary");r.is_object()&&at(r,"used_percent").is_number()) {
      const std::string t=str(j,"timestamp"); if (!limit_.is_object()||str(limit_,"t")<t) limit_={{"t",t},{"used",std::clamp(at(r,"used_percent").get<double>(),0.0,1000.0)},{"minutes",num(r,"window_minutes")},{"resets",num(r,"resets_at")}};
    }
    // the sum of the session so far: what is said twice does not count twice
    const json&s=at(at(p,"info"),"total_token_usage"),&o=at(at(p,"info"),"last_token_usage"); if (!s.is_object()) return;
    auto of=[](const json&x){const int64_t c=num(x,"cached_input_tokens"),w=num(x,"cache_write_input_tokens"); return use{0,std::max<int64_t>(0,num(x,"input_tokens")-c-w),num(x,"output_tokens"),c,w};};
    const use t=of(s); use d; bool less=false,more=false; for (int k=1;k<5;k++) {d[k]=t[k]-f.sum[k]; less|=d[k]<0; more|=d[k]>0;} if (less) d=of(o); else if (!more) return;
    f.sum=t; d[0]=1; one(tool,"",f.model,day,d);
  } else if (tool=="gemini") {
    const json&u=at(j,"tokens"); if (type!="gemini"||!u.is_object()) return; const int64_t c=num(u,"cached");
    one(tool,str(j,"id"),str(j,"model"),day,{1,std::max<int64_t>(0,num(u,"input")-c)+num(u,"tool"),num(u,"output")+num(u,"thoughts"),c,0});
  } else if (tool=="qwen") {
    const json&u=at(j,"usageMetadata"); if (type!="assistant"||!u.is_object()) return; const int64_t c=num(u,"cachedContentTokenCount");
    one(tool,str(j,"uuid"),str(j,"model"),day,{1,std::max<int64_t>(0,num(u,"promptTokenCount")-c),num(u,"candidatesTokenCount")+num(u,"thoughtsTokenCount"),c,0});
  } else if (tool=="copilot") {
    const json&u=at(at(j,"data"),"usage"),&a=at(u,"accounting"); if (type!="session.usage_record"||!u.is_object()) return; const int64_t c=num(u,"cacheReadTokens"),w=num(u,"cacheWriteTokens");
    one(tool,a.is_object()&&!str(a,"sourceSessionId").empty()?str(a,"sourceSessionId")+"/"+std::to_string(num(a,"sequence")):str(j,"id"),str(u,"model"),day,{1,std::max<int64_t>(0,num(u,"inputTokens")-c-w),num(u,"outputTokens"),c,w});
  }
}
void AiUse::lines(const fs::path&p,const std::string&tool) {
  file*f; if (!fresh(p,f)) return;
  if (f->size<f->at) {if (tool=="codex") return; f->at=0;}   // written anew
  std::ifstream i(p,std::ios::binary); i.seekg((std::streamoff)f->at); if (!i) return;
  std::string b(1<<20,0),l; bool skip=false; uint64_t done=f->at,n=0;
  while (i.read(&b[0],(std::streamsize)b.size())||i.gcount()>0) {
    const size_t g=(size_t)i.gcount(); size_t s=0; n+=g;
    while (true) {
      const size_t e=b.find('\n',s); const bool end=e!=std::string::npos&&e<g; const size_t to=end?e:g;
      if (!skip) l.append(b,s,to-s); if (l.size()>(8u<<20)) {l.clear(); skip=true;}      // a picture or so
      if (!end) break; if (!skip&&!l.empty()) line(tool,l,*f);
      l.clear(); skip=false; s=e+1; done=f->at+n-g+s;
    }
    if (n%(8u<<20)==0) std::this_thread::sleep_for(std::chrono::milliseconds(30));       // somebody works on this computer
  }
  f->at=done;                                              // half a line is read again next time
}
void AiUse::whole(const fs::path&p,const std::string&tool) {
  file*f; if (!fresh(p,f)||f->size>(64u<<20)) return; std::ifstream i(p,std::ios::binary); const json j=json::parse(i,nullptr,false); if (!j.is_object()) return;
  if (tool=="gemini") {const json&m=at(j,"messages"); if (m.is_array()) for (auto&x:m) if (at(x,"tokens").is_object()) line(tool,x.dump(-1,' ',false,json::error_handler_t::replace),*f); return;}
  const json&u=at(j,"tokens"),&c=at(u,"cache"); if (!u.is_object()) return;      // opencode, one message
  one(tool,str(j,"id"),str(j,"modelID"),day_of((time_t)(num(at(j,"time"),"created")/1000)),{1,num(u,"input"),num(u,"output")+num(u,"reasoning"),num(c,"read"),num(c,"write")});
}
void AiUse::opencode(const fs::path&p) {
  std::error_code e; if (!fs::exists(p,e)) return; file*f; bool now=fresh(p,f); fs::path w=p; w+="-wal"; if (fs::exists(w,e)) now=fresh(w,f)||now; if (!now) return;
  sql s(p); if (!s.db) return; const std::string from=std::to_string(((int64_t)std::time(nullptr)-DAYS*86400ll)*1000);
  for (auto table:{"message","session_message"}) {
    void*q=nullptr; if (s.prep(s.db,(std::string("SELECT id, data FROM ")+table+" WHERE time_created>="+from).c_str(),-1,&q,nullptr)!=0) {if (q) s.fin(q); continue;}
    while (s.step(q)==100) {
      const char*id=(const char*)s.text(q,0),*d=(const char*)s.text(q,1); if (!id||!d) continue; const json j=json::parse(d,nullptr,false); const json&u=at(j,"tokens"),&c=at(u,"cache"),&m=at(j,"model"); if (!u.is_object()) continue;
      std::string n=str(j,"modelID"); if (n.empty()) n=str(m,"modelID"); if (n.empty()) n=str(m,"id");
      one("opencode",id,n,day_of((time_t)(num(at(j,"time"),"created")/1000)),{1,num(u,"input"),num(u,"output")+num(u,"reasoning"),num(c,"read"),num(c,"write")});
    }
    s.fin(q);
  }
}
json AiUse::look() {
  first_=day_of(std::time(nullptr)-(DAYS-1)*(time_t)86400);
  auto dir=[&](const char*var,fs::path usual){const std::string v=env(var); return v.empty()?home_/usual:fs::u8path(v);};
  const fs::path cx=dir("CODEX_HOME",".codex"),gm=dir("GEMINI_DATA_DIR",fs::path(".gemini")/"tmp"),xdg=dir("XDG_DATA_HOME",fs::path(".local")/"share"),oc=env("OPENCODE_DATA_DIR").empty()?xdg/"opencode":fs::u8path(env("OPENCODE_DATA_DIR"));
  each(dir("CLAUDE_CONFIG_DIR",".claude")/"projects",".jsonl",[&](const fs::path&p){lines(p,"claude");}); if (env("CLAUDE_CONFIG_DIR").empty()) each(home_/".config"/"claude"/"projects",".jsonl",[&](const fs::path&p){lines(p,"claude");});
  for (auto d:{"sessions","archived_sessions"}) each(cx/d,".jsonl",[&](const fs::path&p){
    // a session that was put away is the same one, under the same name
    const std::string n=p.filename().u8string(); if (std::string(d)=="archived_sessions") for (auto&[k,x]:files_) if (k!=p.u8string()&&k.size()>n.size()&&k.compare(k.size()-n.size(),n.size(),n)==0) return;
    lines(p,"codex");
  });
  for (auto x:{".json",".jsonl"}) each(gm,x,[&](const fs::path&p){if (p.u8string().find("chats")!=std::string::npos) {if (p.extension()==".json") whole(p,"gemini"); else lines(p,"gemini");}});
  each(dir("QWEN_DATA_DIR",".qwen")/"projects",".jsonl",[&](const fs::path&p){lines(p,"qwen");});
  each(dir("COPILOT_HOME",".copilot")/"session-state",".jsonl",[&](const fs::path&p){lines(p,"copilot");});
  each(oc/"storage"/"message",".json",[&](const fs::path&p){whole(p,"opencode");}); opencode(oc/"opencode.db");
  json r={{"ai",true},{"who",env("USER").empty()?env("USERNAME"):env("USER")},{"tools",json::object()}};
  for (auto&[t,days]:sum_) {
    while (!days.empty()&&days.begin()->first<first_) days.erase(days.begin());
    if (!days.empty()) r["tools"][t]={{"days",days}};
  }
  if (limit_.is_object()&&r["tools"].contains("codex")) r["tools"]["codex"]["limit"]={{"used",limit_["used"]},{"minutes",limit_["minutes"]},{"resets",limit_["resets"]}};
  return r;
}
