#include "wayland_link.hpp"
#include <algorithm>

namespace {
template<class... A> void nothing(void*,A...) {}
void on_name(void* m,wl_output*,const char* name) {((wayland_link::monitor*)m)->name=name;}
void on_mode(void* m,wl_output*,uint32_t flags,int32_t w,int32_t h,int32_t) {
  if (flags&WL_OUTPUT_MODE_CURRENT) {((wayland_link::monitor*)m)->w=w; ((wayland_link::monitor*)m)->h=h;}
}
void on_place(void* m,wl_output*,int32_t x,int32_t y,int32_t,int32_t,int32_t,const char*,const char*,int32_t) {
  ((wayland_link::monitor*)m)->x=x; ((wayland_link::monitor*)m)->y=y;
}
const wl_output_listener OUTPUT={on_place,on_mode,nothing,nothing,
#ifdef WL_OUTPUT_NAME_SINCE_VERSION
  on_name,nothing
#endif
};
}

void wayland_link::on_global(void* self,wl_registry* r,uint32_t name,const char* i,uint32_t ver) {
  auto* l=(wayland_link*)self;
  if (std::string(i)==wl_output_interface.name) {
    auto m=std::make_unique<monitor>();
    m->id=name;
    m->out=(wl_output*)wl_registry_bind(r,name,&wl_output_interface,std::min(ver,(uint32_t)wl_output_interface.version));
    wl_output_add_listener(m->out,&OUTPUT,m.get());
    l->mons_.push_back(std::move(m));
  } else l->globals_[i]={name,ver};
}
void wayland_link::on_remove(void* self,wl_registry*,uint32_t name) {
  for (auto& m:((wayland_link*)self)->mons_) if (m->id==name) m->gone=true;
}
bool wayland_link::open() {
  static const wl_registry_listener REG={on_global,on_remove};
  dpy=wl_display_connect(nullptr);
  if (!dpy) return false;
  reg_=wl_display_get_registry(dpy);
  wl_registry_add_listener(reg_,&REG,this);
  // the first round brings the list, the second the names of the monitors
  return wl_display_roundtrip(dpy)>=0&&wl_display_roundtrip(dpy)>=0;
}
wayland_link::~wayland_link() {
  if (!dpy) return;
  for (auto& m:mons_) wl_output_destroy(m->out);
  if (reg_) wl_registry_destroy(reg_);
  wl_display_disconnect(dpy);                // the compositor drops whatever else was made on it
}
void* wayland_link::bind(const wl_interface* i,uint32_t newest) {
  auto it=globals_.find(i->name);
  return it==globals_.end()?nullptr:wl_registry_bind(reg_,it->second.name,i,std::min(it->second.version,newest));
}
uint32_t wayland_link::version(const char* i) const {
  auto it=globals_.find(i);
  return it==globals_.end()?0:it->second.version;
}
// old compositors do not tell the names
static std::string id_of(const wayland_link::monitor& m) {return m.name.empty()?"output-"+std::to_string(m.id):m.name;}
std::vector<screen_info> wayland_link::screens() const {
  std::vector<screen_info> v;
  for (const auto& m:mons_) if (!m->gone&&m->w>0&&m->h>0) v.push_back({id_of(*m),m->x,m->y,m->w,m->h,v.empty()});   // wayland has no main one: the first
  sort_screens(v);
  return v;
}
const wayland_link::monitor* wayland_link::pick() const {
  const auto v=screens();
  const screen_info* p=pick_screen(v);
  for (const auto& m:mons_) if (p&&!m->gone&&id_of(*m)==p->id) return m.get();
  return nullptr;
}
