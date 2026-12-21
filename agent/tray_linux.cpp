// the tray of linux desktops: a "status notifier item" on the session's d-bus, which kde, waybar,
// xfce and others show (gnome only with an extension; the program menu has "ask the teacher" too)
#include "tray.hpp"
#ifndef HAVE_GIO
void tray(const std::string&,bool) {}
#else
#include "launch.hpp"
#include <gio/gio.h>
#include <mutex>
#include <thread>
#include <unistd.h>
namespace {
const char*const XML="<node><interface name='org.kde.StatusNotifierItem'>"
  "<property name='Category' type='s' access='read'/><property name='Id' type='s' access='read'/><property name='Title' type='s' access='read'/>"
  "<property name='Status' type='s' access='read'/><property name='IconName' type='s' access='read'/><property name='IconPixmap' type='a(iiay)' access='read'/>"
  "<property name='ToolTip' type='(sa(iiay)ss)' access='read'/><property name='ItemIsMenu' type='b' access='read'/>"
  "<method name='Activate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
  "<method name='SecondaryActivate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
  "<method name='ContextMenu'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
  "<method name='Scroll'><arg type='i' direction='in'/><arg type='s' direction='in'/></method>"
  "<signal name='NewIcon'/><signal name='NewToolTip'/></interface></node>";
std::mutex mu;
std::string url;
bool news=false;
GMainContext*cx=nullptr;
// only the icon's thread:
GDBusConnection*bus=nullptr;
guint obj=0;
std::string name;

GVariant*pics(bool dot) {
  GVariantBuilder b; g_variant_builder_init(&b,G_VARIANT_TYPE("a(iiay)"));
  for (int n:{16,22,24,32,48}) {
    std::vector<unsigned char> d;
    for (uint32_t p:tray_art(n,dot)) for (int s=24;s>=0;s-=8) d.push_back((unsigned char)(p>>s));   // argb, the big end first
    g_variant_builder_add(&b,"(ii@ay)",n,n,g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,d.data(),d.size(),1));
  }
  return g_variant_builder_end(&b);
}
void call(GDBusConnection*,const char*,const char*,const char*,const char*m,GVariant*,GDBusMethodInvocation*v,void*) {
  std::string u;
  {std::lock_guard<std::mutex> l(mu); u=url;}
  if (std::string(m)!="Scroll"&&!u.empty()) open_url(u);
  g_dbus_method_invocation_return_value(v,nullptr);
}
GVariant*get(GDBusConnection*,const char*,const char*,const char*,const char*p,GError**,void*) {
  const std::string k=p;
  bool dot;
  {std::lock_guard<std::mutex> l(mu); dot=news;}
  const char*text=dot?"มีคำตอบใหม่ / New reply":"";
  if (k=="Category") return g_variant_new_string("Communications");
  if (k=="Id") return g_variant_new_string("computer-inspector-ask");
  if (k=="Title") return g_variant_new_string("สอบถามคุณครู / Ask the teacher");
  if (k=="Status") return g_variant_new_string("Active");
  if (k=="IconName") return g_variant_new_string("");
  if (k=="IconPixmap") return pics(dot);
  if (k=="ItemIsMenu") return g_variant_new_boolean(FALSE);
  if (k=="ToolTip") return g_variant_new("(s@a(iiay)ss)","",g_variant_new_array(G_VARIANT_TYPE("(iiay)"),nullptr,0),"สอบถามคุณครู / Ask the teacher",text);
  return nullptr;
}
void enter() {
  g_dbus_connection_call(bus,"org.kde.StatusNotifierWatcher","/StatusNotifierWatcher","org.kde.StatusNotifierWatcher","RegisterStatusNotifierItem",
    g_variant_new("(s)",name.c_str()),nullptr,G_DBUS_CALL_FLAGS_NO_AUTO_START,3000,nullptr,nullptr,nullptr);
}
int show(void*) {
  static GDBusNodeInfo*info=g_dbus_node_info_new_for_xml(XML,nullptr);
  static const GDBusInterfaceVTable vt={call,get,nullptr,{nullptr}};
  static guint own=0;
  bool on;
  {std::lock_guard<std::mutex> l(mu); on=!url.empty();}
  if (!bus) return G_SOURCE_REMOVE;
  if (on&&!obj) {
    obj=g_dbus_connection_register_object(bus,"/StatusNotifierItem",info->interfaces[0],&vt,nullptr,nullptr,nullptr);
    own=g_bus_own_name_on_connection(bus,name.c_str(),G_BUS_NAME_OWNER_FLAGS_NONE,[](GDBusConnection*,const char*,void*){enter();},nullptr,nullptr,nullptr);
  } else if (!on&&obj) {                     // the name is gone, and with it the icon
    g_bus_unown_name(own);
    g_dbus_connection_unregister_object(bus,obj); obj=0;
  } else if (on) for (const char*s:{"NewIcon","NewToolTip"})
    g_dbus_connection_emit_signal(bus,nullptr,"/StatusNotifierItem","org.kde.StatusNotifierItem",s,nullptr,nullptr);
  return G_SOURCE_REMOVE;
}
void run() {
  g_main_context_push_thread_default(cx);
  bus=g_bus_get_sync(G_BUS_TYPE_SESSION,nullptr,nullptr);
  if (!bus) return;                          // no desktop
  g_dbus_connection_set_exit_on_close(bus,FALSE);
  name="org.kde.StatusNotifierItem-"+std::to_string(getpid())+"-1";
  // a tray that starts later, or again
  g_bus_watch_name_on_connection(bus,"org.kde.StatusNotifierWatcher",G_BUS_NAME_WATCHER_FLAGS_NONE,[](GDBusConnection*,const char*,const char*,void*){if (obj) enter();},nullptr,nullptr,nullptr);
  show(nullptr);
  g_main_loop_run(g_main_loop_new(cx,FALSE));
}
}
void tray(const std::string&u,bool n) {
  std::lock_guard<std::mutex> l(mu);
  if (u==url&&n==news) return;
  url=u; news=n;
  if (!cx) {if (u.empty()) return; cx=g_main_context_new(); std::thread(run).detach(); return;}
  GSource*s=g_idle_source_new();
  g_source_set_callback(s,show,nullptr,nullptr);
  g_source_attach(s,cx); g_source_unref(s);
}
#endif
