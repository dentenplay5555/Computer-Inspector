#pragma once
#include <algorithm>
#include <string>
#include <vector>
// names of programs in block lists, the same on the server and the agent (README "Blocked
// programs"). a name is the program's file name without folder, .exe or .app, in lower case;
// * stands for anything ("roblox*")
namespace apps {
constexpr size_t MAX_NAME=80, MAX_LIST=100, MAX_AGENT=2000;

inline std::string norm(std::string s) {
  size_t cut=s.find_last_of("/\\");
  if (cut!=std::string::npos) s=s.substr(cut+1);
  std::string o;
  for (char c:s) {
    if ((unsigned char)c<0x20||c==0x7f||c=='"') continue;
    if (c=='*'&&!o.empty()&&o.back()=='*') continue;
    o+=c>='A'&&c<='Z'?(char)(c+32):c;
  }
  size_t a=o.find_first_not_of(' '),b=o.find_last_not_of(' ');
  o=a==std::string::npos?std::string():o.substr(a,b-a+1);
  for (const char*x:{".mui",".exe",".app"})
    if (o.size()>4&&o.compare(o.size()-4,4,x)==0) o.resize(o.size()-4);
  return o;
}
// both already norm()
inline bool match(const std::string&rule,const std::string&name) {
  size_t r=0,n=0,star=std::string::npos,back=0;
  while (n<name.size()) {
    if (r<rule.size()&&rule[r]=='*') {star=r++; back=n;}
    else if (r<rule.size()&&rule[r]==name[n]) {r++; n++;}
    else if (star!=std::string::npos) {r=star+1; n=++back;}
    else return false;
  }
  while (r<rule.size()&&rule[r]=='*') r++;
  return r==rule.size();
}
// parts of the desktop itself. the agent only spares them in the system's own folders, so a
// game renamed to explorer.exe is not safe
inline bool system_name(const std::string&n) {
  static const std::vector<std::string> v={
    "system","registry","smss","csrss","wininit","winlogon","services","lsass","svchost","fontdrvhost","dwm","explorer",
    "sihost","taskhostw","ctfmon","conhost","dllhost","rundll32","runtimebroker","logonui","lockapp","userinit","applicationframehost",
    "shellexperiencehost","startmenuexperiencehost","searchapp","searchhost","searchui","textinputhost","securityhealthsystray","audiodg","spoolsv",
    "launchd","windowserver","loginwindow","finder","dock","systemuiserver","controlcenter","notificationcenter","coreaudiod","universalaccessd","usernoted","cfprefsd",
    "systemd","dbus-daemon","dbus-broker","xorg","xwayland","hyprland","sway","gnome-shell","gnome-session-binary","kwin_wayland","kwin_x11","plasmashell","ksmserver",
    "pipewire","pipewire-pulse","wireplumber","xdg-desktop-portal","polkitd"};
  return std::find(v.begin(),v.end(),n)!=v.end();
}
// what focus mode leaves on the screen besides the teacher's programs, in the system's own
// folders only: the desktop itself, its dialogs, and what a student may need to see or to type
inline bool focus_spares(const std::string&n) {
  static const std::vector<std::string> v={
    "narrator","magnify","osk","tabtip","utilman","atbroker","sethc","voiceaccess","livecaptions","consent","credentialuibroker","pickerhost","openwith","printdialog","splwow64",
    "snippingtool","screenclippinghost","shellhost","voiceover","assistiveaccess","orca","onboard"};
  return system_name(n)||n.rfind("xdg-desktop-portal",0)==0||std::find(v.begin(),v.end(),n)!=v.end();
}
// why a rule cannot be used ("" when it can)
inline std::string bad_rule(const std::string&n) {
  if (n.empty()||n.size()>MAX_NAME) return "bad name";
  if (n.find('*')!=std::string::npos&&n.size()-std::count(n.begin(),n.end(),'*')<3) return "too wide";
  if (system_name(n)) return "system";
  return "";
}
}
