#!/usr/bin/env python3
"""Tests Wake on LAN: a copy of build/server, pretend agents, and the real build/agent once. The
signals are for made-up hardware addresses, so no computer wakes up. Seeing them needs port 9 (on
Linux: root), the rest is checked without. Takes a minute: that long until a computer counts as off.
macOS and Linux. Needs ports 8080 and 8081 free. Only the Python standard library is used.
"""
import hashlib, http.client, json, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore, pin_from_args, join_key_from_args
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
for port in (8080, 8081):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-wake-"))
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
def send(name, data, ck=None, n=4 * 1024 * 1024, **to):
    s, j = call(ck or adm, "/file", {"name": name, "size": len(data), **(to or {"id": "PC-1"})})
    if s != 200: return s, j
    for at in range(0, len(data), n):
        r = call(ck or adm, "/file/data", raw=data[at:at + n], X_File=j["f"], X_At=at)
        if r[0] != 200: return r
    return j["f"]
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def machine(id): return next((x for x in call(adm, "/snapshot")[1]["machines"] if x["id"] == id), {})
def asleep(): return sorted(call(adm, "/snapshot")[1].get("asleep", ["?"]))
def meta():
    try: return json.load(open(os.path.join(srvdir, "machines.json"))).get("macs", {})
    except (OSError, ValueError): return {}
def packets(s=1.5):
    out, end = set(), time.time() + s
    while ear and time.time() < end:
        try: d = ear.recv(2000)
        except (socket.timeout, BlockingIOError): continue
        if len(d) == 102 and d[:6] == b"\xff" * 6 and d[6:] == d[6:12] * 16: out.add(d[6:12].hex(":"))
    return out
def on(id, mac):
    a = Agent("127.0.0.1", 8080, pin, id, store, join).connect()
    a.send({"type": "head", "id": id, "os": "linux", "cpu_model": "x", "core": 2, "ram_tot_mb": 1000, "thumb": True, **({"mac": mac} if mac else {})})
    a.send({"type": "metrics", "id": id, "os": "linux", "ts": 1, "cpu": 1, "ram": {"per": 1, "total_mb": 1000, "used_mb": 10}, "disk": {"per": 1, "tot_gb": 10, "use_gb": 1}, "net": {"rx_kbps": 0, "tx_kbps": 0}})
    return a
A, B, B2 = "02:c1:00:00:00:0a", "02:c1:00:00:00:0b", "02:c1:00:00:00:bb"      # 02: made up, never a real card
ear = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); ear.settimeout(.2)
try: ear.bind(("", 9))
except OSError: ear = None; print("skip  seeing the signal: port 9 is not free or needs root here")
seen = lambda want: ear is None or packets() == want
up = lambda: socket.socket().connect_ex(("127.0.0.1", 8081)) == 0
try:
    check("the server starts", until(up))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join, ip = me["pin"], me["join_key"], me["ip"]; store = KeyStore(os.path.join(tmp, "keys.json"), pin)
    ag = subprocess.Popen([os.path.join(agdir, "agent"), "--host", ip, "--pin", pin, "--id", "REAL", "--join-key", join], cwd=agdir, env={**os.environ, "HOME": home, "PATH": fake + ":" + os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    check("the real agent tells its card's address", until(lambda: machine("REAL").get("wake") is True, 15) and len(meta().get("REAL", [""])[0]) == 17, (ip, machine("REAL"), meta()))
    mine = meta().get("REAL", ["?"])[0]; cards = subprocess.run(["ifconfig"] if sys.platform == "darwin" else ["ip", "link"], capture_output=True, text=True).stdout
    check("and it is one of this computer", mine in cards, mine)
    ag.terminate(); ag.wait(10); check("removed, so that it is left alone here", call(adm, "/forget", {"id": "REAL"})[0] == 200)
    for x in (on("PC-A", A), on("PC-B", B), on("PC-C", None), on("PC-D", "zz:c1:00:00:00:0b"), on("PC-B", B2)): x.close()
    check("kept, the last one first", until(lambda: meta().get("PC-B") == [B2, B] and meta().get("PC-A") == [A]), meta()); check("a bad address is not", "PC-D" not in meta() and "PC-C" not in meta())
    check("nothing to wake while they are on", asleep() == [] and call(adm, "/wake", {"all": True})[0] == 409 and call(adm, "/wake", {"id": "PC-A"})[0] == 409)
    r = call(adm, "/group", {"name": "g", "ids": ["PC-B", "PC-C"]}); gid = r[1].get("id"); check("a group", r[0] == 200, r)
    check("off after a while", until(lambda: asleep() == ["PC-A", "PC-B"], 45), asleep())
    packets(.1); r = call(adm, "/wake", {"id": "PC-A"}); check("one computer", r == (200, {"ok": True, "ids": ["PC-A"]}) and seen({A}), r)
    r = call(adm, "/wake", {"group": gid}); check("a group: both cards of PC-B", r[0] == 200 and r[1]["ids"] == ["PC-B"] and seen({B, B2}), r)
    check("unknown ones", call(adm, "/wake", {"group": "g99"})[0] == 404 and call(adm, "/wake", {"id": "nobody"})[0] == 409 and call(adm, "/wake", {})[0] == 400)
    r = call(adm, "/wake", {"ids": ["PC-A", "nobody"]}); check("some of them", r[0] == 200 and r[1]["ids"] == ["PC-A"], r)
    srv.send_signal(signal.SIGINT); srv.wait(10); srv = serve(); check("after a new start of the server", until(up)); adm = login("test-password", "admin")
    check("they are still there, off, and can be woken", until(lambda: asleep() == ["PC-A", "PC-B"]) and machine("PC-A").get("status") == "offline" and machine("PC-A").get("wake") is True, (asleep(), machine("PC-A")))
    r = call(adm, "/wake", {"all": True}); check("all of them", r[0] == 200 and r[1]["ids"] == ["PC-A", "PC-B"] and seen({A, B, B2}), r)
    a = on("PC-A", A); check("one that came back is not woken", until(lambda: asleep() == ["PC-B"]), asleep()); a.close()
    check("audit log", all(x in audit() for x in ("wake-up signal to PC-A (1 computer)", 'wake-up signal to group "g" (1 computer)', "wake-up signal to all computers (2 computers)")))
finally:
    if ag and ag.poll() is None: ag.terminate(); ag.wait(10)
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
