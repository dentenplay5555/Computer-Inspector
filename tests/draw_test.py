#!/usr/bin/env python3
"""Tests drawing on the student's screen as far as the server goes: a copy of build/server, and this
script as the agent and as the teacher's browser. The windows themselves need a screen (docs/to-test.md).
macOS and Linux. Needs ports 8080 and 8081 free. Only the Python standard library is used.
"""
import hashlib, http.client, json, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, WS, Agent, KeyStore, pin_from_args, join_key_from_args
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
for port in (8080, 8081):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-draw-"))
home, srvdir, agdir, fake = (os.path.join(tmp, x) for x in ("home", "srv", "agent", "bin"))
down = os.path.join(home, "Downloads" if sys.platform == "darwin" else "ดาวน์โหลด")
for d in (srvdir, agdir, fake, down, home + "/.config"): os.makedirs(d)
open(home + "/.config/user-dirs.dirs", "w").write('XDG_DOWNLOAD_DIR="$HOME/ดาวน์โหลด"\n')
for n in ("osascript", "notify-send"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "NOTICE $*" >> "{tmp}/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ag, hlp = serve(), None, None
def call(ck, path, body=None, raw=None, **h):
    c = http.client.HTTPSConnection("127.0.0.1", 8081, context=TLS, timeout=30)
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
def view(cookie, pc="PC-1"): return WS("127.0.0.1", 8081, "/remote?id=" + pc, pin, headers=f"Cookie: {cookie}\r\nOrigin: https://127.0.0.1:8081\r\n")
def got(**m):
    """what the agent receives after the browser sends m, without the type; None: nothing"""
    v.send(json.dumps({"type": "draw", **m})); v.send(json.dumps({"type": "key"})); r = None
    while True:
        x = json.loads(recv())
        if x["type"] == "remote_draw": r = {k: y for k, y in x.items() if k != "type"}
        if x["type"] == "remote_key": return r
def recv():
    d = ag.ws.recv(5)
    if d is None: raise ConnectionError("nothing came")
    return d
up = lambda: socket.socket().connect_ex(("127.0.0.1", 8081)) == 0
v = None
try:
    check("the server starts", until(up))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    ag = Agent("127.0.0.1", 8080, pin, "PC-1", KeyStore(os.path.join(tmp, "keys.json"), pin), join); ag.connect()
    ag.ws.send(json.dumps({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "remote": True, "input": True, "draw": True}))
    ag.ws.send(json.dumps({"type": "metrics", "os": "windows", "cpu": 12, "ram": {"per": 30}, "disk": {"per": 40}, "net": {"rx_kbps": 3, "tx_kbps": 1}}))
    check("the dashboard is told that it can", until(lambda: any(x["id"] == "PC-1" and x["draw"] for x in call(adm, "/snapshot")[1]["machines"])))
    v = view(adm)
    while json.loads(recv())["type"] != "remote": pass
    check("a new line", got(op="s", id=1, c="e11d48", w=6) == {"op": "s", "id": 1, "c": "e11d48", "w": 6})
    check("its points", got(op="p", id=1, p=[0, 0, 10000, 5000]) == {"op": "p", "id": 1, "p": [0, 0, 10000, 5000]})
    long = [10000] * 1024; check("a long piece in one go", got(op="p", id=1, p=long) == {"op": "p", "id": 1, "p": long})
    check("undo and clear, and nothing else with them", [got(op="u", id=1, x=2), got(op="c", p=[1])] == [{"op": "u", "id": 1}, {"op": "c"}])
    wrong = [dict(op="s", id=1, c="red", w=6), dict(op="s", id=-1, c="e11d48", w=6), dict(op="s", id=1, c="e11d48", w=101), dict(op="p", id=1, p=[1]), dict(op="p", id=1, p=[0, 10001]), dict(op="p", id=1, p=[0, "1"]),
             dict(op="p", id=1, p=[0, 1.5]), dict(op="p", id=1, p=[0] * 1026), dict(op="p", p=[0, 0]), dict(op="u"), dict(op="x", id=1), dict(op=3)]
    check("wrong ones go nowhere", [x for x in wrong if got(**x)] == [], [x for x in wrong if got(**x)])
    ag.send({"type": "remote_state", "state": "draw", "why": "no way", "more": 1}); r = {}
    while r.get("state") != "draw": r = json.loads(v.recv(5))
    check("the teacher hears why not", r == {"type": "remote_state", "state": "draw", "why": "no way"}, r)
    check("audit log: once for each view", audit().count("drawing on the screen of PC-1") == 1, audit())
finally:
    if v: v.close()
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
