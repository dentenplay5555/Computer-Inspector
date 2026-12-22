#include "auth.hpp"
#include "common/keys.hpp"
#include "agent/json.hpp"
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <mbedtls/pkcs5.h>
#include <mbedtls/sha256.h>
using json=nlohmann::json;

namespace {
std::mutex pbkdf_mu;
std::condition_variable pbkdf_cv;
unsigned pbkdf_active=0;
class pbkdf_slot {
public:
  pbkdf_slot() {
    std::unique_lock<std::mutex> lock(pbkdf_mu);
    pbkdf_cv.wait(lock,[]{return pbkdf_active<2;});
    ++pbkdf_active;
  }
  ~pbkdf_slot() {
    {std::lock_guard<std::mutex> lock(pbkdf_mu); --pbkdf_active;}
    pbkdf_cv.notify_one();
  }
};
}

static int64_t now_ms_() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}

static std::string hex(const unsigned char* p,size_t n) {
  static const char* hx="0123456789abcdef";
  std::string s;
  for (size_t i=0;i<n;i++) {s+=hx[p[i]>>4]; s+=hx[p[i]&15];}
  return s;
}
static std::string pbkdf2(const std::string& pw,const std::string& salt,int iter) {
  pbkdf_slot slot;
  unsigned char out[32];
  if (mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,(const unsigned char*)pw.data(),pw.size(),
                                    (const unsigned char*)salt.data(),salt.size(),(unsigned)iter,sizeof out,out)!=0) return std::string();
  return hex(out,sizeof out);
}
static std::string sha(const std::string& s) {
  unsigned char h[32];
  mbedtls_sha256((const unsigned char*)s.data(),s.size(),h,0);
  return hex(h,sizeof h);
}

auth::auth(std::string dir):dir_(std::move(dir)) {}

const char* role_name(int r) {return r==TEACHER?"teacher":r==STAFF?"staff":r==ADMIN?"admin":"";}
int role_of(const std::string& s) {return s=="teacher"?TEACHER:s=="staff"?STAFF:s=="admin"?ADMIN:NOBODY;}

std::string auth::clean_name(std::string s) {
  while (!s.empty()&&s.back()==' ') s.pop_back();
  while (!s.empty()&&s[0]==' ') s.erase(0,1);
  if (s.empty()||s.size()>32) return "";
  for (char& c:s) {
    if (c>='A'&&c<='Z') c=(char)(c+32);
    if (!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-')) return "";
  }
  return s;
}

bool auth::load(std::string& err) {
  std::lock_guard<std::mutex> lock(mu_);
  std::string p=dir_+"/auth.json";
  std::error_code ec;
  if (!std::filesystem::exists(p,ec)) return true;       // no account yet
  std::ifstream f(p,std::ios::binary);
  std::stringstream ss;
  ss<<f.rdbuf();
  json j=json::parse(ss.str(),nullptr,false);
  std::map<std::string,user> m;
  auto read=[&](const json& u,const std::string& name,int role,bool on){
    user x;
    x.role=role; x.on=on;
    if (u.contains("salt")&&u["salt"].is_string()) x.salt=u["salt"].get<std::string>();
    if (u.contains("hash")&&u["hash"].is_string()) x.hash=u["hash"].get<std::string>();
    if (u.contains("iter")&&u["iter"].is_number_integer()) x.iter=u["iter"].get<int>();
    if (clean_name(name)!=name||!role||x.salt.empty()||x.hash.empty()||x.iter<=0||m.count(name)) return false;
    m[name]=x;
    return true;
  };
  bool ok=j.is_object();
  if (ok&&j.contains("users")&&j["users"].is_array()) {
    for (const auto& u:j["users"])
      ok=ok&&u.is_object()&&u.contains("name")&&u["name"].is_string()&&u.contains("role")&&u["role"].is_string()
        &&read(u,u["name"].get<std::string>(),role_of(u["role"].get<std::string>()),!u.contains("on")||u["on"]!=false);
  }
  else ok=ok&&j.contains("pw")&&j["pw"].is_object()&&read(j["pw"],"admin",ADMIN,true);
  if (!ok||m.empty()) {err=p+" is damaged; remove it to start again with a new administrator password"; return false;}
  users_=m;
  return true;
}

bool auth::save() {
  json a=json::array();
  for (const auto& [n,u]:users_) a.push_back({{"name",n},{"role",role_name(u.role)},{"on",u.on},{"salt",u.salt},{"iter",u.iter},{"hash",u.hash}});
  return write_secret_file(dir_+"/auth.json",json{{"users",a}}.dump(2)+"\n");
}

bool auth::has_password() const {std::lock_guard<std::mutex> lock(mu_); return !users_.empty();}
int auth::admins() const {int n=0; for (const auto& [k,u]:users_) n+=u.on&&u.role==ADMIN; return n;}

// salt, hash and iter for a new password. "" or why not
static std::string hash_new(const std::string& pw,std::string& salt,std::string& hash,int& iter) {
  if (pw.size()<8) return "too short";
  if (pw.size()>256) return "too long";
  salt=rand_hex(16);
  iter=600000;                                            // owasp 2023 for pbkdf2-hmac-sha256
  hash=pbkdf2(pw,salt,iter);
  return salt.empty()||hash.empty()?"cannot hash":"";
}

std::string auth::set_password(const std::string& pw,std::string& name) {
  user n;
  const std::string why=hash_new(pw,n.salt,n.hash,n.iter);
  if (!why.empty()) return why;
  std::lock_guard<std::mutex> lock(mu_);
  const auto was=users_;
  if (name.empty()) {
    auto a=users_.find("admin");
    if (a!=users_.end()&&a->second.role==ADMIN) name="admin";
    else for (const auto& [k,u]:users_) if (u.role==ADMIN) {name=k; break;}
    if (name.empty()) {name="admin"; n.role=ADMIN;}
  }
  else if (!users_.count(name)) return "unknown";
  auto it=users_.find(name);
  if (!n.role) n.role=it->second.role;
  users_[name]=n;                                         // and on again: this is also the way back in
  if (!save()) {users_=was; return "cannot save";}
  end_sessions(name,"");
  return "";
}

std::string auth::add(const std::string& name,int role,const std::string& pw) {
  if (name.empty()||clean_name(name)!=name) return "bad name";
  if (!*role_name(role)) return "bad role";
  {std::lock_guard<std::mutex> lock(mu_); if (users_.count(name)) return "exists";}
  user n;
  const std::string why=hash_new(pw,n.salt,n.hash,n.iter);
  if (!why.empty()) return why;
  n.role=role;
  std::lock_guard<std::mutex> lock(mu_);
  if (users_.count(name)) return "exists";
  if (users_.size()>=200) return "too many";
  users_[name]=n;
  if (!save()) {users_.erase(name); return "cannot save";}
  return "";
}

std::string auth::change(const std::string& name,int role,int on,const std::string& pw,const std::string& keep) {
  user n;
  if (!pw.empty()) {const std::string why=hash_new(pw,n.salt,n.hash,n.iter); if (!why.empty()) return why;}
  std::lock_guard<std::mutex> lock(mu_);
  auto it=users_.find(name);
  if (it==users_.end()) return "unknown";
  const user was=it->second;
  user& u=it->second;
  if (role) u.role=role;
  if (on>=0) u.on=on!=0;
  if (!pw.empty()) {u.salt=n.salt; u.hash=n.hash; u.iter=n.iter;}
  if (!admins()) {u=was; return "last admin";}
  if (!save()) {u=was; return "cannot save";}
  if (!pw.empty()||!u.on) end_sessions(name,keep);
  return "";
}

std::string auth::drop(const std::string& name) {
  std::lock_guard<std::mutex> lock(mu_);
  auto it=users_.find(name);
  if (it==users_.end()) return "unknown";
  const user was=it->second;
  users_.erase(it);
  if (!admins()) {users_[name]=was; return "last admin";}
  if (!save()) {users_[name]=was; return "cannot save";}
  end_sessions(name,"");
  return "";
}

std::vector<auth::account> auth::accounts() const {
  const int64_t n=now_ms_();
  std::lock_guard<std::mutex> lock(mu_);
  std::vector<account> v;
  for (const auto& [k,u]:users_) {
    account a{k,u.role,u.on,0};
    for (const auto& [t,s]:sess_) a.sessions+=s.name==k&&n-s.seen<=60000;
    v.push_back(a);
  }
  return v;
}

int auth::strike(const std::string& key,int most,int64_t n) {
  fails& f=fail_[key];
  if (n-f.last>3600000) f=fails{};
  f.last=n;
  if (++f.n<most) return 0;
  f.lock_ms=f.lock_ms?std::min<int64_t>(f.lock_ms*2,15LL*60*1000):60000;
  f.until=n+f.lock_ms;
  f.n=0;
  return (int)(f.lock_ms/1000);
}

auth::who auth::verify(const std::string& ip,std::string name,const std::string& pw,std::string& why,int& retry_s) {
  const int64_t n=now_ms_();
  user u;
  std::string key;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (name.empty()&&users_.size()==1) name=users_.begin()->first;
    else name=clean_name(name);
    key=ip+" "+name;
    if (fail_.size()>5000) for (auto it=fail_.begin();it!=fail_.end();) it=n-it->second.last>3600000?fail_.erase(it):std::next(it);
    for (const std::string& k:{ip,key}) {
      auto it=fail_.find(k);
      if (it==fail_.end()||it->second.until<=n) continue;
      why="locked";
      retry_s=std::max(retry_s,(int)((it->second.until-n+999)/1000));
    }
    if (why=="locked") return {};
    auto it=users_.find(name);
    if (it!=users_.end()) u=it->second;
  }
  // a name that does not exist takes as long, and gets the same answer
  const bool known=!u.hash.empty();
  const bool right=same_secret(pbkdf2(pw,known?u.salt:"-",known?u.iter:600000),known?u.hash:std::string(64,'-'));
  std::lock_guard<std::mutex> lock(mu_);
  if (known&&right&&u.on) {fail_.erase(key); return {name,u.role};}
  retry_s=std::max(strike(key,5,n),strike(ip,30,n));
  why=retry_s?"locked":"wrong";
  return {};
}

std::string auth::new_session(const std::string& name) {
  std::string t=rand_hex(32);
  if (t.empty()) return t;
  int64_t n=now_ms_();
  std::lock_guard<std::mutex> lock(mu_);
  sess_[sha(t)]=sess{name,n,n};
  return t;
}

auth::who auth::session(const std::string& token,int64_t now) {
  if (token.size()!=64) return {};
  std::lock_guard<std::mutex> lock(mu_);
  auto it=sess_.find(sha(token));
  if (it==sess_.end()) return {};
  auto u=users_.find(it->second.name);
  if (now-it->second.seen>IDLE_MS||now-it->second.created>MAX_MS||u==users_.end()||!u->second.on) {sess_.erase(it); return {};}
  it->second.seen=now;
  return {u->first,u->second.role};
}

void auth::logout(const std::string& token) {std::lock_guard<std::mutex> lock(mu_); sess_.erase(sha(token));}

void auth::end_sessions(const std::string& name,const std::string& keep) {
  const std::string k=sha(keep);
  for (auto it=sess_.begin();it!=sess_.end();) it=it->second.name==name&&it->first!=k?sess_.erase(it):std::next(it);
}

int auth::active(int64_t now,int64_t within_ms) const {
  std::lock_guard<std::mutex> lock(mu_);
  int c=0;
  for (auto&[k,s]:sess_) if (now-s.seen<=within_ms) c++;
  return c;
}

// at 32 MB (some 300,000 lines) the newest 8 MB stay, for the timeline. the whole file is kept as audit-<date>.log
static constexpr size_t LOG_MOST=32u*1024*1024,LOG_KEEP=8u*1024*1024;
void auth::log_old() {
  namespace fs=std::filesystem;
  const fs::path p=dir_+"/audit.log",tmp=dir_+"/audit.log.tmp";
  std::string s;
  {
    std::ifstream f(p,std::ios::binary); f.seekg(-(std::streamoff)LOG_KEEP,std::ios::end);
    s.resize(LOG_KEEP); f.read(s.data(),(std::streamsize)s.size()); s.resize((size_t)f.gcount());
    if (const size_t k=s.find('\n');k!=std::string::npos) s.erase(0,k+1);          // whole lines
  }
  {std::ofstream f(tmp,std::ios::binary|std::ios::trunc); f<<s; if (!f.flush()) return;}
  std::error_code e; fs::permissions(tmp,fs::status(p,e).permissions(),e);
  const std::time_t t=std::time(nullptr); char d[32]; std::strftime(d,sizeof d,"%Y%m%d-%H%M%S",std::gmtime(&t));
  fs::rename(p,dir_+"/audit-"+d+".log",e); if (!e) fs::rename(tmp,p,e);
}
void auth::audit(const std::string& ip,const std::string& what) {
  std::time_t t=std::time(nullptr);
  std::tm u{};
#ifdef _WIN32
  localtime_s(&u,&t);
#else
  localtime_r(&t,&u);
#endif
  char ts[32];
  std::strftime(ts,sizeof ts,"%Y-%m-%d %H:%M:%S",&u);
  std::string line=std::string(ts)+"  "+(ip.empty()?"-":ip)+"  "+what;
  for (char& c:line) if (c=='\n'||c=='\r') c=' ';      // one event, one line
  {
    std::lock_guard<std::mutex> lock(log_);
    std::ofstream f(dir_+"/audit.log",std::ios::app|std::ios::binary);
    f<<line<<'\n'; f.flush();
    if (f.tellp()>(std::streamoff)LOG_MOST) {f.close(); log_old();}
  }
  if (heard) heard(ip,what);
}
