#!/usr/bin/env python3
"""Tests student messages and raised hands: a copy of build/server and the real build/agent with a
made-up home folder, and this script as the student's browser. macOS and Linux. Needs ports 8080, 8081
and 8083 free (CI_PORT=8280: 8280 and 8281). Only the Python standard library is used.
"""
import hashlib, http.client, json, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore, pin_from_args, join_key_from_args
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
for port in (PORT, HTTP):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-chat-"))
home, srvdir, agdir, fake = (os.path.join(tmp, x) for x in ("home", "srv", "agent", "bin"))
down = os.path.join(home, "Downloads" if sys.platform == "darwin" else "ดาวน์โหลด")
for d in (srvdir, agdir, fake, down, home + "/.config"): os.makedirs(d)
open(home + "/.config/user-dirs.dirs", "w").write('XDG_DOWNLOAD_DIR="$HOME/ดาวน์โหลด"\n')
for n in ("osascript", "notify-send"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "NOTICE $*" >> "{tmp}/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ag, hlp = serve(), None, None
def call(ck, path, body=None, raw=None, **h):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    post = body is not None or raw is not None
    c.request("POST" if post else "GET", path, raw if raw is not None else json.dumps(body) if post else None,
              {"Content-Type": "application/json" if raw is None else "application/octet-stream", "Cookie": ck, **{k.replace("_", "-"): str(v) for k, v in h.items()}})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, None
def login(pw, name):
    call("", "/login", {"password": pw, "name": name}); return call.head.get("Set-Cookie", "").split(";")[0]
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.1)
    return False
def send(name, data, ck=None, n=4 * 1024 * 1024, **to):
    s, j = call(ck or adm, "/file", {"name": name, "size": len(data), **(to or {"id": "PC-1"})})
    if s != 200: return s, j
    for at in range(0, len(data), n):
        r = call(ck or adm, "/file/data", raw=data[at:at + n], X_File=j["f"], X_At=at)
        if r[0] != 200: return r
    return j["f"]
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def page(path, body=None, raw=None, port=8083, **h):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=30)
    hd = {"Content-Type": "application/json" if raw is None else "application/octet-stream", **{k.replace("_", "-"): str(v) for k, v in h.items()}}
    try:
        c.request("GET" if body is None and raw is None else "POST", path, raw if raw is not None else json.dumps(body) if body is not None else None, hd)
        r = c.getresponse(); d = r.read(); page.head = dict(r.getheaders())
    except OSError: return 0, None
    finally: c.close()
    try: return r.status, json.loads(d)
    except ValueError: return r.status, d.decode()
def info(): return call(adm, "/snapshot")[1]["chat"]["pcs"].get("PC-1", {})
def thread(**m): return call(adm, "/chat/get", {"id": "PC-1", **m})[1]["msgs"]
def upload(name, data, n=1048576):
    r = page("/file", {"name": name, "size": len(data)})
    if r[0] != 200: return r[1]["why"]
    for at in range(0, len(data), n):
        a = page("/piece", raw=data[at:at + n], X_File=r[1]["f"], X_At=at)
        if a[0] != 200: return a[1]["why"]
    return ""
def download(f, size):
    out = b""
    while len(out) < size:
        c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=20); c.request("POST", "/chat/file", json.dumps({"id": "PC-1", "f": f, "at": len(out)}), {"Content-Type": "application/json", "Cookie": adm}); r = c.getresponse(); d = r.read(); c.close()
        if r.status != 200: return None
        out += d
    return out
open(f"{fake}/xdg-open", "w").write(f'#!/bin/sh\necho "$*" >> "{tmp}/opened"\n'); os.chmod(f"{fake}/xdg-open", 0o755)
def opened(): return open(os.path.join(tmp, "opened")).read() if os.path.exists(os.path.join(tmp, "opened")) else ""
def notes(): return open(os.path.join(tmp, "notices"), encoding="utf8").read() if os.path.exists(os.path.join(tmp, "notices")) else ""
# the icon in the notification area. linux: on a d-bus of its own, so that nothing is shown on this desktop
bus = None
if sys.platform != "darwin" and shutil.which("dbus-daemon") and shutil.which("gdbus"):
    bus = subprocess.Popen(["dbus-daemon", "--session", "--nofork", "--print-address=1"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    os.environ["DBUS_SESSION_BUS_ADDRESS"] = bus.stdout.readline().strip()
elif sys.platform != "darwin": os.environ["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=/nonexistent"
def item(what, *a): return subprocess.run(["gdbus", "call", "--session", "--dest", f"org.kde.StatusNotifierItem-{ag.pid}-1", "--object-path", "/StatusNotifierItem", "--method", what, *a], capture_output=True, text=True).stdout
def icon():
    if sys.platform == "darwin": return subprocess.run(["pgrep", "-P", str(ag.pid), "-f", "tray-window"], capture_output=True).returncode == 0
    return "Ask the teacher" in item("org.freedesktop.DBus.Properties.Get", "org.kde.StatusNotifierItem", "Title")
def reply(): return "New reply" in item("org.freedesktop.DBus.Properties.Get", "org.kde.StatusNotifierItem", "ToolTip")
with_icon = sys.platform == "darwin" or bus
def agent(): return subprocess.Popen([os.path.join(agdir, "agent"), "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "PC-1", "--join-key", join], cwd=agdir, env={**os.environ, "HOME": home, "PATH": fake + ":" + os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
os.environ.pop("XDG_DATA_HOME", None); os.makedirs(home + "/Desktop")
cut = home + ("/Desktop/สอบถามคุณครู Ask the teacher.webloc" if sys.platform == "darwin" else "/.local/share/applications/computer-inspector-ask.desktop")
up = lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0
try:
    check("the server starts", until(up))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    ag = agent(); until(lambda: any(x["id"] == "PC-1" for x in call(adm, "/snapshot")[1]["machines"]), 15); time.sleep(1)
    check("off at first: no page, no shortcut", page("/")[0] == 0 and not os.path.exists(cut))
    check("on", call(adm, "/chat/on", {"on": True})[0] == 200 and until(lambda: page("/")[0] == 200))
    check("the page", "<title>" in page("/")[1] and "default-src 'none'" in page.head["Content-Security-Policy"])
    check("the shortcut, and the student is told", until(lambda: os.path.exists(cut) and "127.0.0.1:8083" in open(cut, encoding="utf8").read() and "Ask the teacher" in notes()), notes())
    if with_icon: check("the icon in the notification area", until(icon))
    if bus:
        item("org.kde.StatusNotifierItem.Activate", "0", "0"); check("a click opens the page", until(lambda: "http://127.0.0.1:8083/" in opened()), opened())
    check("the picture for the shortcut", (os.path.exists(home + "/.local/share/icons/hicolor/scalable/apps/computer-inspector-ask.svg") if sys.platform != "darwin" else b"com.apple.ResourceFork" in subprocess.run(["xattr", cut], capture_output=True).stdout))
    check("only from this page", [page("/state", Host="evil.example")[0], page("/say", {"text": "x"}, Origin="https://evil.example")[0], page("/say", {"text": "x"}, Content_Type="text/plain")[0], page("/state", Host="localhost:8083")[0]] == [403, 403, 400, 200])
    addr = [x for x in (me["ip"],) if not x.startswith("127.")]
    check("only on this computer", not addr or socket.socket().connect_ex((addr[0], 8083)) != 0)
    check("a message", page("/say", {"text": "ข้อ 3 ทำยังไงครับ <b>"}) [0] == 200 and until(lambda: info().get("fresh") == 1) and thread()[0]["text"] == "ข้อ 3 ทำยังไงครับ <b>", thread())
    check("the bell", any(x["kind"] == "ask" and x["pc"] == "PC-1" for x in call(adm, "/snapshot")[1]["notices"]))
    check("empty and too long ones", page("/say", {"text": "  "})[1]["why"] == "empty message" and "too long" in page("/say", {"text": "x" * 501})[1]["why"])
    check("seen", until(lambda: (thread(seen=thread()[-1]["n"]), info().get("fresh") == 0)[1]))
    check("the answer", call(adm, "/chat/say", {"id": "PC-1", "text": "ดูหน้า 12"})[0] == 200 and until(lambda: [m.get("me") for m in page("/state")[1]["msgs"]] == [True, False]) and until(lambda: "ดูหน้า 12" in notes()), notes())
    if bus: check("the icon shows an unread answer, until it was seen", until(reply) and page("/state?front")[0] == 200 and until(lambda: not reply()))
    n = notes(); page("/state?front"); call(adm, "/chat/say", {"id": "PC-1", "text": "second"}); time.sleep(1.5)
    check("no notice while the page is in front", notes() == n)
    data = os.urandom(5 * 1048576 + 77); w = upload("../การบ้าน.pdf", data); m = thread()[-1]
    check("a file", w == "" and m["name"] == "การบ้าน.pdf" and m["size"] == len(data), (w, m))
    check("it arrived whole", download(m["f"], len(data)) == data)
    check("bad files", [upload("a", b""), page("/file", {"name": "x", "size": 201 * 1048576})[1]["why"], page("/piece", raw=b"x", X_File="0" * 16, X_At=0)[1]["why"]] == ["size", "size", "unknown"])
    check("another computer's file", call(adm, "/chat/file", {"id": "PC-2", "f": m["f"], "at": 0})[0] == 404)
    check("hand up", page("/hand", {"on": True})[0] == 200 and until(lambda: info().get("hand", 0) > 0) and until(lambda: page("/state")[1]["hand"] is True) and any(x["kind"] == "hand" for x in call(adm, "/snapshot")[1]["notices"]))
    page("/hand", {"on": False}); until(lambda: page("/state")[1]["hand"] is False); page("/hand", {"on": True, "text": "ข้อ 3"})
    check("the question and the place in the queue", until(lambda: (page("/state")[1]["help"] or {}).get("before") == 0) and page("/state")[1]["help"]["text"] == "ข้อ 3" and until(lambda: any(q["text"] == "ข้อ 3" for q in call(adm, "/snapshot")[1]["help"])))
    check("lowered by the teacher", call(adm, "/chat/hand", {"id": "PC-1"})[0] == 200 and until(lambda: page("/state")[1]["hand"] is False))
    page("/hand", {"on": True}); check("all lowered", call(adm, "/chat/hand", {"all": True})[0] == 200 and until(lambda: page("/state")[1]["hand"] is False and not info().get("hand")))
    r = [page("/say", {"text": f"spam {i}"})[1].get("why") for i in range(20)]; check("not too many", r[0] is None and r[-1] == "too many", r)
    k = len(thread()); srv.send_signal(signal.SIGINT); srv.wait(10)
    check("the server is off: said so", until(lambda: page("/state")[1]["online"] is False) and page("/say", {"text": "x"})[1]["why"] == "offline")
    srv = serve(); until(up); adm = login("test-password", "admin")
    check("all of it is still there", until(lambda: len(thread()) == k and download(m["f"], len(data)) == data, 5) if until(lambda: any(x["id"] == "PC-1" for x in call(adm, "/snapshot")[1]["machines"]), 40) else False)
    check("and the page goes on", until(lambda: page("/state")[1]["online"] is True and len(page("/state")[1]["msgs"]) == k))
    t0 = time.time(); check("off again: the page and the shortcut go", call(adm, "/chat/on", {"on": False})[0] == 200 and until(lambda: page("/")[0] == 0 and not os.path.exists(cut)) and time.time() - t0 < 6, time.time() - t0)
    if with_icon: check("and the icon", until(lambda: not icon()))
    check("on again", call(adm, "/chat/on", {"on": True})[0] == 200 and until(lambda: page("/")[0] == 200))
    check("deleted", call(adm, "/chat/clear", {"id": "PC-1"})[0] == 200 and thread() == [] and os.listdir(os.path.join(srvdir, "student-messages")) == ["log.json"] and until(lambda: page("/state")[1]["msgs"] == []), os.listdir(os.path.join(srvdir, "student-messages")))
    check("audit log", all(x in audit() for x in ("messages from students on", "message from PC-1: ข้อ 3", "answer to PC-1: ดูหน้า 12", 'file from PC-1: "การบ้าน.pdf" (5.0 MB)', 'file "การบ้าน.pdf" from PC-1 downloaded', "hand raised by PC-1", "messages with PC-1 deleted")), audit()[-900:])
    ag.terminate(); ag.wait(10); ag = None
    with socket.socket() as k: check("the page ends with the agent", k.connect_ex(("127.0.0.1", 8083)) != 0)
finally:
    if bus: bus.terminate()
    if ag and ag.poll() is None: ag.terminate(); ag.wait(10)
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
