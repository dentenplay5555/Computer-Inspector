#include "docker_make.hpp"
#include "docker.hpp"
#include "install.hpp"
#include "prog.hpp"
#include "common/exedir.hpp"
#include "common/safe.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifndef _WIN32
#include <unistd.h>
#endif
using json=nlohmann::json; namespace fs=std::filesystem; using namespace dk;
namespace {
json bad(const std::string&w) {return {{"st","fail"},{"why",w}};}
json list(const json&j) {return j.is_array()?j:json::array();}
bool yes(const json&j) {return j.is_boolean()?j.get<bool>():j.is_string()&&j=="true";}
// a program with full rights: only from places that students cannot change
std::string compose_exe() {
#ifdef _WIN32
  char b[300]=""; size_t n=0; if (getenv_s(&n,b,sizeof b,"ProgramW6432")||!n) if (getenv_s(&n,b,sizeof b,"ProgramFiles")||!n) return "";
  for (const char*p:{"\\Docker\\Docker\\resources\\cli-plugins\\docker-compose.exe","\\Docker\\cli-plugins\\docker-compose.exe"}) {std::error_code e; if (fs::is_regular_file(fs::u8path(std::string(b)+p),e)) return std::string(b)+p;}
#else
  if (const char*t=std::getenv("CI_DOCKER_COMPOSE");t&&geteuid()!=0) return t;       // the tests' own
  for (const char*p:{"/usr/lib/docker/cli-plugins/docker-compose","/usr/libexec/docker/cli-plugins/docker-compose","/usr/local/lib/docker/cli-plugins/docker-compose","/usr/local/libexec/docker/cli-plugins/docker-compose",
      "/usr/bin/docker-compose","/usr/local/bin/docker-compose","/Applications/Docker.app/Contents/Resources/cli-plugins/docker-compose"})
    if (access(p,X_OK)==0&&(geteuid()!=0||only_admins(p))) return p;
#endif
  return "";
}
bool good_project(const std::string&s) {
  if (s.empty()||s.size()>63||s[0]=='-'||s[0]=='_') return false;
  return s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")==std::string::npos;
}
std::string last_line(const std::string&s) {
  std::string t=sw_tail(s); const size_t n=t.rfind('\n'); if (n!=std::string::npos) t=t.substr(n+1);
  return t.size()>160?t.substr(0,160):t;
}
// what a layer has, of what it needs
struct pulling {
  std::map<std::string,std::pair<double,double>> at; std::string why; std::chrono::steady_clock::time_point told{}; std::function<void(int)> say;
  void eat(std::string&got) {
    const size_t h=got.find("\r\n\r\n"); if (h==std::string::npos||got.size()<12||std::atoi(got.c_str()+9)!=200) return;
    size_t p=h+4;
    for (size_t nl;(nl=got.find('\n',p))!=std::string::npos;p=nl+1) {
      const json j=json::parse(got.begin()+(long)p,got.begin()+(long)nl,nullptr,false); if (!j.is_object()) continue;
      if (const std::string e=str(dk::at(j,{"error"}));!e.empty()) why=e.substr(0,300);
      const std::string id=str(dk::at(j,{"id"})),s=str(dk::at(j,{"status"})); if (id.empty()) continue;
      const double all=num(dk::at(j,{"progressDetail","total"}));
      if (s=="Downloading"&&all>0) at[id]={num(dk::at(j,{"progressDetail","current"})),all};
      else if (at.count(id)&&(s=="Download complete"||s=="Pull complete"||s=="Extracting")) at[id].first=at[id].second;
    }
    got.erase(h+4,p-h-4);
    double a=0,b=0; for (auto&[k,v]:at) {a+=v.first; b+=v.second;}
    if (const auto now=std::chrono::steady_clock::now();b>0&&now-told>std::chrono::seconds(1)) {told=now; say((int)(a*100/b));}
  }
};
fs::path home(const std::string&project) {return fs::u8path(exe_dir())/"compose"/project;}
// is this path inside the project's own folder
bool inside(const std::string&p,const std::string&dir) {return p==dir||(p.size()>dir.size()&&p.compare(0,dir.size(),dir)==0&&(p[dir.size()]=='/'||p[dir.size()]=='\\'));}
}
bool compose_here() {return !compose_exe().empty();}

std::vector<std::string> run_risks(const json&m) {
  std::vector<std::string> r;
  if (yes(at(m,{"privileged"}))) r.push_back("privileged");
  if (yes(at(m,{"hostnet"}))) r.push_back("host-network");
  // a named volume belongs to docker, everything else is a folder of this computer
  for (auto&x:list(at(m,{"mounts"}))) if (const std::string f=str(at(x,{"from"}));f.find('/')!=std::string::npos||f.find('\\')!=std::string::npos) r.push_back("folder:"+f);
  return r;
}
// config: what `docker compose config` made of the file, with everything filled in
std::vector<std::string> compose_risks(const json&c,const std::string&dir) {
  std::vector<std::string> r; auto add=[&](const std::string&s){if (std::find(r.begin(),r.end(),s)==r.end()&&r.size()<40) r.push_back(s);};
  auto path=[&](const std::string&p){if (!p.empty()&&!inside(p,dir)) add("folder:"+p);};
  if (const json s=at(c,{"services"});s.is_object()) for (auto&[n,x]:s.items()) {
    if (yes(at(x,{"privileged"}))) add("privileged");
    if (str(at(x,{"network_mode"}))=="host") add("host-network");
    for (auto k:{"pid","ipc","userns_mode","uts","cgroup"}) if (str(at(x,{k}))=="host") add(std::string("host-")+k);
    for (auto&q:list(at(x,{"cap_add"}))) add("cap:"+str(q));
    for (auto&q:list(at(x,{"devices"}))) add("device:"+(q.is_string()?str(q):str(at(q,{"source"}))));
    for (auto&q:list(at(x,{"device_cgroup_rules"}))) add("device:"+str(q));
    for (auto&q:list(at(x,{"security_opt"}))) add("security:"+str(q));
    if (at(x,{"provider"}).is_object()) add("provider:"+str(at(x,{"provider","type"})));      // compose starts a program of this computer
    for (auto&q:list(at(x,{"volumes"}))) if (const std::string t=str(at(q,{"type"}));t=="bind"||t=="npipe") path(str(at(q,{"source"})));
    if (const std::string b=str(at(x,{"build","context"}));b.find("://")==std::string::npos&&b.rfind("git@",0)!=0) path(b);
    for (auto&q:list(at(x,{"ports"}))) {const std::string ip=str(at(q,{"host_ip"})); if (ip!="127.0.0.1"&&ip!="::1") {const json p=at(q,{"published"}); add("port:"+(p.is_string()?str(p):p.is_number()?p.dump():"?"));}}
  }
  for (auto k:{"secrets","configs"}) if (const json s=at(c,{k});s.is_object()) for (auto&[n,x]:s.items()) path(str(at(x,{"file"})));
  if (const json s=at(c,{"volumes"});s.is_object()) for (auto&[n,x]:s.items()) path(str(at(x,{"driver_opts","device"})));
  return r;
}

DockerMaker::DockerMaker(text say):say_(std::move(say)),th_([this]{run();}) {}
DockerMaker::~DockerMaker() {{std::lock_guard<std::mutex> l(mu_); stop_=true;} cv_.notify_all(); th_.join();}
void DockerMaker::push(const json&m) {
  const std::string j=str(at(m,{"job"})); if (j.empty()||j.size()>40) return;
  {
    std::lock_guard<std::mutex> l(mu_);
    if (st_.count(j)) {say_(st_[j]); return;}
    if (q_.size()>=50) {say_({{"type","docker_job"},{"job",j},{"st","fail"},{"why","too much is waiting on this computer"}}); return;}
    q_.push_back(m); st_[j]={{"type","docker_job"},{"job",j},{"st","run"}}; order_.push_back(j);
    if (order_.size()>100) {st_.erase(order_.front()); order_.pop_front();}
  }
  cv_.notify_all();
}
void DockerMaker::known() {std::lock_guard<std::mutex> l(mu_); json v=json::array(); for (auto&[k,s]:st_) v.push_back(s); say_({{"type","docker_jobs"},{"list",v}});}
void DockerMaker::tell(const std::string&job,json s) {s["type"]="docker_job"; s["job"]=job; std::lock_guard<std::mutex> l(mu_); st_[job]=s; say_(s);}
void DockerMaker::run() {
  while (true) {
    json m;
    {std::unique_lock<std::mutex> l(mu_); cv_.wait(l,[&]{return stop_||!q_.empty();}); if (stop_) return; m=std::move(q_.front()); q_.pop_front();}
    const std::string job=str(at(m,{"job"})); json r=bad("failed"); tell(job,{{"st","run"}});
    safe("Docker",[&]{r=one(m);});
    std::cout<<"Docker, "<<str(at(m,{"kind"}))<<" "<<str(at(m,{at(m,{"project"}).is_string()?"project":"image"}))<<": "<<str(r["st"])<<(r.contains("why")?" ("+str(r["why"])+")":"")<<std::endl;
    tell(job,r);
  }
}
json DockerMaker::one(const json&m) {
  const std::string k=str(at(m,{"kind"}));
  if (k=="run") return make(m);
  if (k=="up"||k=="down") return compose(m);
  if (k!="pull") return bad("too old");
  const std::string w=pull(str(at(m,{"job"})),str(at(m,{"image"}))); return w.empty()?json{{"st","ok"}}:bad(w);
}
std::string DockerMaker::pull(const std::string&job,const std::string&image) {
  if (!good_image(image)) return "unknown image";
  std::string name=image,tag; const size_t c=image.rfind(':'),s=image.rfind('/');
  if (image.find('@')==std::string::npos) {if (c!=std::string::npos&&(s==std::string::npos||c>s)) {name=image.substr(0,c); tag=image.substr(c+1);} else tag="latest";}
  tell(job,{{"st","run"},{"text","pull"}});
  pulling p; p.say=[&](int n){tell(job,{{"st","run"},{"text","pull"},{"pct",n}});};
  const ans a=ask("POST","/images/create?fromImage="+enc(name)+(tag.empty()?"":"&tag="+enc(tag)),30*60*1000,"",[&](std::string&g){p.eat(g);},&stop_);
  return !a.why.empty()?a.why:p.why;
}
json DockerMaker::make(const json&m) {
  const std::string job=str(at(m,{"job"})),image=str(at(m,{"image"})),name=str(at(m,{"name"}));
  if (!good_image(image)) return bad("unknown image");
  if (const auto r=run_risks(m);!r.empty()&&!yes(at(m,{"risky"}))) return {{"st","ask"},{"risks",r}};
  const ans have=ask("GET","/images/"+image+"/json"); if (!have.why.empty()&&have.st!=404) return bad(have.why);
  if (have.st==404||yes(at(m,{"fresh"}))) if (const std::string w=pull(job,image);!w.empty()) return bad(w);
  tell(job,{{"st","run"},{"text","make"}});
  json h={{"RestartPolicy",{{"Name",str(at(m,{"restart"}))}}}},b={{"Image",image},{"Env",list(at(m,{"env"}))}};
  if (const json c=list(at(m,{"cmd"}));!c.empty()) b["Cmd"]=c;
  json open=json::object(),bind=json::object(),mounts=json::array();
  for (auto&x:list(at(m,{"ports"}))) {
    const std::string in=std::to_string((int)num(at(x,{"inside"})))+"/"+(str(at(x,{"proto"}))=="udp"?"udp":"tcp"); open[in]=json::object();
    if (!bind.contains(in)) bind[in]=json::array();
    bind[in].push_back({{"HostIp",yes(at(x,{"open"}))?"":"127.0.0.1"},{"HostPort",std::to_string((int)num(at(x,{"host"})))}});
  }
  for (auto&x:list(at(m,{"mounts"}))) {
    const std::string f=str(at(x,{"from"}));
    mounts.push_back({{"Type",f.find('/')!=std::string::npos||f.find('\\')!=std::string::npos?"bind":"volume"},{"Source",f},{"Target",str(at(x,{"to"}))},{"ReadOnly",yes(at(x,{"ro"}))}});
  }
  if (!open.empty()) {b["ExposedPorts"]=open; h["PortBindings"]=bind;}
  if (!mounts.empty()) h["Mounts"]=mounts;
  if (const double v=num(at(m,{"mem"}));v>0) h["Memory"]=(int64_t)(v*1048576);
  if (const double v=num(at(m,{"cpus"}));v>0) h["NanoCpus"]=(int64_t)(v*1e9);
  if (yes(at(m,{"privileged"}))) h["Privileged"]=true;
  if (yes(at(m,{"hostnet"}))) h["NetworkMode"]="host";
  b["HostConfig"]=h;
  const ans a=ask("POST","/containers/create"+(name.empty()?"":"?name="+enc(name)),60000,b.dump()); if (!a.why.empty()) return bad(a.why);
  const std::string id=str(at(json::parse(a.body,nullptr,false),{"Id"})); if (!good_id(id)) return bad("it does not answer");
  if (const ans s=ask("POST","/containers/"+id+"/start",60000);!s.why.empty()) {ask("DELETE","/containers/"+id+"?force=1&v=1",40000); return bad(s.why);}      // it never ran: nothing is lost
  // one that ends at once is mostly a mistake, and worth saying
  for (int i=0;i<15&&!stop_;i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  const json now=json::parse(ask("GET","/containers/"+id+"/json").body,nullptr,false); json r={{"st","ok"},{"id",id}}; if (const auto k=run_risks(m);!k.empty()) r["risks"]=k;
  if (const std::string s=str(at(now,{"State","Status"}));s=="exited"||s=="restarting"||s=="dead") r["note"]="ended:"+std::to_string((int)num(at(now,{"State","ExitCode"})));
  return r;
}
json DockerMaker::compose(const json&m) {
  const std::string job=str(at(m,{"job"})),p=str(at(m,{"project"})),exe=compose_exe(); const bool up=str(at(m,{"kind"}))=="up";
  if (!good_project(p)) return bad("not a project name");
  if (exe.empty()) return bad("no compose");
  std::error_code e; const fs::path dir=home(p),file=dir/"compose.yaml",fresh=dir/"new.yaml"; const bool mine=fs::exists(file,e);
#ifdef _WIN32
  const std::vector<std::string> env;
#else
  std::vector<std::string> env={"DOCKER_HOST="+sock()}; const char*h=std::getenv("HOME"); env.push_back(std::string("HOME=")+(geteuid()==0?"/root":h?h:"/"));
#endif
  std::vector<std::string> a={exe,"--ansi","never","-p",p}; auto with=[&](std::vector<std::string> v){auto x=a; x.insert(x.end(),v.begin(),v.end()); return x;};
  auto said=[&](const std::string&s){tell(job,{{"st","run"},{"text","compose"},{"line",last_line(s)}});};
  auto ended=[&](const prog_res&r){const std::string t=sw_tail(r.err); return !r.why.empty()?r.why:t.empty()?"it ended with code "+std::to_string(r.code):t;};
  auto tidy=[&]{fs::remove(fresh,e); if (!mine) {fs::remove(dir,e);}};     // only when it is empty
  if (!up) {
    std::vector<std::string> v; if (mine) v={"-f",file.u8string(),"--project-directory",dir.u8string()};
    v.push_back("down"); if (yes(at(m,{"volumes"}))) v.push_back("-v");
    const prog_res r=prog(with(v),env,30,stop_,said); if (!r.why.empty()||r.code!=0) return bad(ended(r));
    if (mine) {fs::remove(file,e); fs::remove(dir,e);}
    return {{"st","ok"}};
  }
  const std::string y=str(at(m,{"yaml"})); if (y.empty()||y.size()>256*1024) return bad("the file is empty or too large");
  // passwords are often in it: only for the one this service runs as
  fs::create_directories(dir,e); if (e) return bad("the folder of the helper cannot be written");
  fs::permissions(dir,fs::perms::owner_all,e); fs::permissions(dir.parent_path(),fs::perms::owner_all,e);
  {std::ofstream o(fresh,std::ios::binary|std::ios::trunc); o<<y; if (!o.flush()) {o.close(); tidy(); return bad("the folder of the helper cannot be written");}}
  tell(job,{{"st","run"},{"text","check"}});
  const prog_res c=prog(with({"-f",fresh.u8string(),"--project-directory",dir.u8string(),"config","--format","json"}),env,2,stop_);
  const json conf=json::parse(c.out,nullptr,false);
  if (!c.why.empty()||c.code!=0||!conf.is_object()) {tidy(); return bad(ended(c));}
  std::vector<std::string> risk=compose_risks(conf,dir.u8string());
  if (!mine) {
    // the same name, but not from here: compose would change or delete what is there
    const ans o=ask("GET","/containers/json?all=1&filters="+enc(json{{"label",json::array({"com.docker.compose.project="+p})}}.dump()));
    if (!o.why.empty()) {tidy(); return bad(o.why);}
    if (const json l=json::parse(o.body,nullptr,false);l.is_array()&&!l.empty()) risk.insert(risk.begin(),"project:"+p);
  }
  if (!risk.empty()&&!yes(at(m,{"risky"}))) {tidy(); return {{"st","ask"},{"risks",risk}};}
  fs::rename(fresh,file,e); if (e) {tidy(); return bad("the folder of the helper cannot be written");}
  const prog_res r=prog(with({"-f",file.u8string(),"--project-directory",dir.u8string(),"up","-d","--remove-orphans"}),env,30,stop_,said);
  json z=r.why.empty()&&r.code==0?json{{"st","ok"}}:bad(ended(r)); if (!risk.empty()) z["risks"]=risk; return z;
}
