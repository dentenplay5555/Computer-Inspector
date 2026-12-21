#!/usr/bin/env python3
"""Tests the server's part of focus mode with made-up computers: lists, start, end, the time, restarts.
macOS and Linux. Needs ports 8080 and 8081 free, or two others: CI_PORT=8280. Only the Python standard
library is used. Hiding windows needs a real desktop, see docs/to-test.md.
"""
import http.client, json, os, re, shutil, signal, socket, subprocess, sys, tempfile, time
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
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-focus-"))
home, srvdir, agdir, fake = (os.path.join(tmp, x) for x in ("home", "srv", "agent", "bin"))
down = os.path.join(home, "Downloads" if sys.platform == "darwin" else "ดาวน์โหลด")
for d in (srvdir, agdir, fake, down, home + "/.config"): os.makedirs(d)
open(home + "/.config/user-dirs.dirs", "w").write('XDG_DOWNLOAD_DIR="$HOME/ดาวน์โหลด"\n')
for n in ("osascript", "notify-send", "open", "xdg-open"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "{n} $*" >> "{tmp}/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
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
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def alog(): return open(os.path.join(tmp, "alog"), encoding="utf8").read() if os.path.exists(os.path.join(tmp, "alog")) else ""
def notes(): return open(os.path.join(tmp, "notices"), encoding="utf8").read() if os.path.exists(os.path.join(tmp, "notices")) else ""
def agent(): return subprocess.Popen([os.path.join(agdir, "agent"), "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "PC-1", "--join-key", join], cwd=agdir, env={**os.environ, "HOME": home, "PATH": fake + ":" + os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
class Pc:                                    # a made-up computer
    def __init__(self, i, focus="", host="127.0.0.1"):
        self.i = i; self.a = Agent(host, PORT, pin, i, KeyStore(os.path.join(tmp, i), pin), join).connect(); self.now = None
        h = {"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "block": True}
        if focus is not None: h["focus"] = focus
        self.a.ws.send(json.dumps(h))
        self.a.ws.send(json.dumps({"type": "metrics", "os": "windows", "cpu": 1, "ram": {"per": 1}, "disk": {"per": 1}, "net": {"rx_kbps": 0, "tx_kbps": 0}}))
    def focus(self, f, s=4):                 # the next "focus" that is as wanted
        end = time.time() + s
        while time.time() < end:
            m = json.loads(self.a.ws.recv(max(.1, end - time.time())) or "{}")
            if m.get("type") == "focus" and f(m): return m
def make(ck=None, **m): return call(ck or adm, "/focus", {"id": "", "name": "Exam", "kind": "all", "target": "", "apps": ["WINWORD.EXE", "chrome"], "sites": [], "mins": 45, **m})
def lists(): return {x["id"]: x for x in (call(adm, "/snapshot")[1] or {}).get("focus", [])}
def go(i, on=True, mins=45): return call(adm, "/focus/run", {"id": i, "on": on, "mins": mins})[0]
up = lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0
own = "groups and all computers leave the server's own computer out"
try:
    check("the server starts", until(up))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    a, b, old = Pc("PC-1"), Pc("PC-2"), Pc("PC-3", None)
    check("nothing at first", (a.focus(lambda m: True) or {}).get("on") is False and until(lambda: len(call(adm, "/snapshot")[1]["machines"]) == 3) and lists() == {})
    e = lambda **m: make(**m)[1]["error"]
    check("bad ones", [e(name=" "), e(apps=[]), e(apps=["a*"]), e(sites=["com"]), e(sites=["1.2.3.4"]), e(kind="x"), e(kind="pc", target="nope"), e(kind="group", target="g9"), e(mins=-1), e(mins=721), e(mins="5"), e(id="f9")]
          == ["no name", "no apps", "too wide", "site wide", "bad site", "unknown target", "unknown target", "unknown target", "bad time", "bad time", "bad time", "unknown"])
    r = make(kind="pc", target="PC-1", apps=["C:\\Office\\WINWORD.EXE", "chrome", "Chrome.exe", "explorer.exe"]); f = r[1]["id"]
    check("a list, off at first", r[0] == 200 and until(lambda: f in lists()) and lists()[f]["on"] is False and lists()[f]["apps"] == ["winword", "chrome", "explorer"], lists())
    t0 = time.time() * 1000; check("on", go(f, mins=30) == 200); m = a.focus(lambda m: m["on"])
    check("the computer is told, with the time", m and m["apps"] == ["chrome", "explorer", "winword"] and abs(m["until"] - t0 - 30 * 60000) < 5000, m)
    check("the others are not", b.focus(lambda m: m["on"], 1) is None)
    check("the dashboard knows", until(lambda: lists()[f]["on"] and lists()[f]["until"] == m["until"]) and {x["id"]: x["focus"] for x in call(adm, "/snapshot")[1]["machines"]} == {"PC-1": "", "PC-2": "", "PC-3": "old"})
    check("changed while it is on", make(id=f, kind="pc", target="PC-1", apps=["excel"])[0] == 200 and (a.focus(lambda m: m["on"]) or {}).get("apps") == ["excel"] and until(lambda: lists()[f]["apps"] == ["excel"]) and lists()[f]["until"] == m["until"])
    g = make(name="Web", kind="pc", target="PC-1", apps=["code"], sites=["https://www.Wikipedia.org/wiki"])[1]["id"]; go(g, mins=0)
    m = a.focus(lambda m: len(m.get("apps", [])) == 2)
    check("two lists: what either allows. no websites without the filter", m and m["apps"] == ["code", "excel"] and m["until"] == 0 and m["sites"] == [], m)
    a.a.ws.send(json.dumps({"type": "unfocused", "app": "game.exe", "why": ""})); a.a.ws.send(json.dumps({"type": "unfocused", "app": "tool.exe\nx", "why": "admin"}))
    check("what was hidden is in the log", until(lambda: "focus mode on PC-1: game.exe hidden" in audit() and "tool.exe x could not be hidden: admin" in audit()), audit()[-300:])
    check("the card tells what could not be hidden", until(lambda: [x["hit"] and x["hit"]["app"] for x in call(adm, "/snapshot")[1]["machines"] if x["id"] == "PC-1"] == ["tool.exe x"]))
    u = lists()[f]["until"]; srv.send_signal(signal.SIGINT); srv.wait(10); srv = serve(); until(up); adm = login("test-password", "admin")
    check("goes on after a restart of the server", until(lambda: f in lists()) and lists()[f]["until"] == u and lists()[g]["on"] and lists()[g]["until"] == 0)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as k:   # sends nothing, only asks for our address
        try: k.connect(("192.0.2.1", 9)); lan = k.getsockname()[0]
        except OSError: lan = ""
    if lan: far = Pc("PC-4", host=lan); check("one that comes over the network", far.focus(lambda m: True) and until(lambda: any(x["id"] == "PC-4" for x in call(adm, "/snapshot")[1]["machines"])))
    a = Pc("PC-1"); check("a computer that comes back is told", (a.focus(lambda m: m["on"]) or {}).get("apps") == ["code", "excel"])
    check("ended", go(g, False) == 200 and (a.focus(lambda m: True) or {}).get("apps") == ["excel"] and go(f, False) == 200 and (a.focus(lambda m: True) or {}).get("on") is False)
    # the time runs out: the file is changed as if it had been started long ago
    go(f, mins=1); until(lambda: lists()[f]["on"]); srv.send_signal(signal.SIGINT); srv.wait(10); p = os.path.join(srvdir, "machines.json"); j = json.load(open(p))
    for x in j["focus"]: x["until"] = int(time.time() * 1000) + 6000 if x["id"] == f else x["until"]
    j["focus"].append({"id": "f77", "name": "broken", "apps": 5}); json.dump(j, open(p, "w")); srv = serve(); until(up); adm = login("test-password", "admin")
    a = Pc("PC-1"); check("over by itself", (a.focus(lambda m: m["on"]) or {}).get("on") and a.focus(lambda m: not m["on"], 9) is not None and until(lambda: not lists()[f]["on"]) and 'focus mode "Exam" is over' in audit())
    check("a damaged one is left out", "f77" not in lists())
    q = call(adm, "/group", {"name": "row", "ids": ["PC-1"]})[1]["id"]; w = make(name="Row", kind="group", target=q)[1]["id"]; go(w)
    check(own, a.focus(lambda m: m["on"], 1.5) is None)
    call(adm, "/group/delete", {"id": q}); check("goes with its group", until(lambda: w not in lists()))
    check("deleted", call(adm, "/focus/delete", {"id": f})[0] == 200 and until(lambda: f not in lists()) and call(adm, "/focus/delete", {"id": f})[0] == 404 and go(f) == 404)
    check("not signed in", make(ck="x=1")[0] == 401 and call("", "/focus/run", {"id": g, "on": True, "mins": 5})[0] == 401)
    check("audit log", all(x in audit() for x in ('focus list "Exam" for PC-1: winword, chrome, explorer', 'focus mode "Exam" on for PC-1, 30 minutes', 'focus mode "Web" on for PC-1', 'focus mode "Web" ended for PC-1', 'focus list "Exam" deleted')), audit()[-900:])
    print("all good" if not bad else f"{bad} wrong")
finally:
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    shutil.rmtree(tmp, ignore_errors=True)
sys.exit(bool(bad))
