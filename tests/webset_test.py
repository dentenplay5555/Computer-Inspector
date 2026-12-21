#!/usr/bin/env python3
"""Tests how Windows computers are told to set themselves up for the website filter: a copy of
build/server and made-up agents that come over the network. What the agent then does on Windows
is not tested here. Needs a second network
address (Tailscale, a virtual network), port 53 free, and ports 8080 and 8081, or two others:
CI_PORT=8280 uses 8280 and 8281. Only the Python standard library is used.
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
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-webset-"))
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
def mine(to):                                # this computer's address on the way there
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as k:
        try: k.connect((to, 9)); return k.getsockname()[0]
        except OSError: return ""
# agents from the server's own address are left out, so these need another one of this computer
lan = os.environ.get("CI_ADDR") or next((x for x in (mine("100.100.100.100"), mine("192.168.165.2"), mine("172.17.0.2")) if x and x != mine("192.0.2.1")), "")
if not lan: srv.terminate(); srv.wait(); shutil.rmtree(tmp); sys.exit("this needs a second network address (Tailscale, a virtual network); give one with CI_ADDR=")
class Pc:
    def __init__(self, i, host="127.0.0.1", web=None):
        self.i, self.host, self.web = i, host, web; self.join()
    def join(self):
        self.a = Agent(self.host, PORT, pin, self.i, KeyStore(os.path.join(tmp, self.i), pin), join).connect()
        self.a.ws.send(json.dumps({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, **({"web_setup": self.web} if self.web else {})}))
        self.a.ws.send(json.dumps({"type": "metrics", "os": "windows", "cpu": 1, "ram": {"per": 1}, "disk": {"per": 1}, "net": {"rx_kbps": 0, "tx_kbps": 0}}))
    def asked(self, s=1.5):                  # what it is told within that time
        end = time.time() + s
        while time.time() < end:
            try: m = json.loads(self.a.ws.recv(max(.05, end - time.time())) or "{}")
            except (OSError, ValueError): return None
            if m.get("type") == "web_setup": return m
    def done(self, why=""):
        self.web.update({} if why else {"on": True, "guard": self.web["has"]})
        self.a.ws.send(json.dumps({"type": "web_setup_done", "ok": not why, **({"failed": why} if why else {}), **self.web}))
fresh = lambda **m: {"why": "", "on": False, "guard": False, "has": True, **m}
def ws(i): return next((m for m in call(adm, "/snapshot")[1]["machines"] if m["id"] == i), {})
def st(i): return next((m["ws"] for m in call(adm, "/snapshot")[1]["machines"] if m["id"] == i), None)
def flip(on): return call(adm, "/webfilter", {"on": on, "dns": "1.1.1.1"})
up = lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0
try:
    check("the server starts", until(up))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    a, b, c, d = Pc("PC-A", lan, fresh()), Pc("PC-B", lan, fresh(why="not admin")), Pc("PC-C", lan), Pc("PC-D", "127.0.0.1", fresh())
    check("each computer's state", until(lambda: [st(x) for x in ("PC-A", "PC-B", "PC-C", "PC-D")] == ["todo", "no", "old", "own"]), [st(x) for x in ("PC-A", "PC-B", "PC-C", "PC-D")])
    check("nothing while the filter is off", a.asked() is None and call(adm, "/websetup", {"all": True})[0] == 409)
    r = flip(True); check("the filter is on", r[0] == 200 and r[1]["web"]["running"], r)
    m = a.asked(); check("turning it on starts the setup", m == {"type": "web_setup", "http": HTTP} and st("PC-A") in ("todo", "run"), m)
    check("not where it cannot, nor on the server's computer", b.asked(.7) is None and c.asked(.7) is None and d.asked(.7) is None)
    check("shown as at work", until(lambda: st("PC-A") == "run")); a.done()
    check("done", until(lambda: st("PC-A") == "ok") and ws("PC-A")["ws_guard"] and ws("PC-A")["ws_why"] == "", ws("PC-A"))
    a.a.close(); a.join(); check("a new connection does not repeat it", a.asked() is None and until(lambda: st("PC-A") == "ok"))
    r = call(adm, "/websetup", {"id": "PC-A"}); check("again from the dashboard", r[0] == 200 and a.asked() is not None, r)
    check("not twice at once", call(adm, "/websetup", {"id": "PC-A"})[0] == 409)
    a.done("No answer from 10.0.0.1.\nx"); check("why it failed", until(lambda: ws("PC-A")["ws_why"] == "No answer from 10.0.0.1. x"), ws("PC-A"))
    a.web = fresh(); a.a.close(); a.join(); check("tried by itself after a new connection", a.asked() is not None); a.done("No answer from 10.0.0.1.")
    check("failed", until(lambda: st("PC-A") == "bad")); check("and then left alone", a.asked() is None)
    a.web = fresh(on=True, has=False); a.a.close(); a.join(); check("complete without a guard.exe", a.asked() is None and until(lambda: st("PC-A") == "ok") and not ws("PC-A")["ws_guard"])
    a.web = fresh(on=True); a.a.close(); a.join(); check("a missing guard is added", a.asked() is not None); a.done(); time.sleep(1.5)     # the snapshot is up to a second old
    r = call(adm, "/websetup", {"all": True}); check("all of them", r == (200, {"ok": True, "n": 1}) and a.asked() is not None, r); a.done()
    for i in ("PC-B", "PC-C", "PC-D", "nope"): check("refused for " + i, call(adm, "/websetup", {"id": i})[0] == 409)
    check("no target", call(adm, "/websetup", {})[0] == 400)
    call(adm, "/users/add", {"name": "ann", "role": "teacher", "password": "password-1", "mine": "test-password"}); ann = login("password-1", "ann")
    check("not for teachers, nor without a login", call(ann, "/websetup", {"all": True})[0] == 403 and call("", "/websetup", {"all": True})[0] == 401)
    call(adm, "/users/add", {"name": "ben", "role": "staff", "password": "password-1", "mine": "test-password"}); ben = login("password-1", "ben")
    check("the certificate is for administrators only", [call(k, "/webcert", {"on": True})[0] for k in (ann, ben, "")] == [403, 403, 401] and not os.path.exists(os.path.join(srvdir, "webca.pem")))
    log = open(os.path.join(srvdir, "audit.log"), encoding="utf8").read(); check("written down", "website filter setup of PC-A started" in log and "website filter setup on PC-A: done" in log)
finally:
    if srv and srv.poll() is None: srv.terminate(); srv.wait(10)
    shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bool(bad))
