#!/usr/bin/env python3
"""Tests processes, network, inventory, health and computers lost at the same time: a copy of build/server,
made-up agents and one real build/agent. Needs ports 8080
and 8081 free (CI_PORT=8280: 8280 and 8281). Only the Python standard library is used.
"""
import http.client, json, os, shutil, socket, struct, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore, pin_from_args, join_key_from_args
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
HEALTH = {"up": 5000, "temp": 61, "bat": {"per": 80, "plug": True, "health": 77, "cycles": 300}, "x": "y"}
def DATA(i): return {"procs": [{"pid": 5, "name": "a<b>", "cpu": 3.5, "ram": 10, "hung": False}], "net": {"gateway": "10.0.0.1", "dns": {"ok": True, "ms": 3}, "ifs": [], "pings": []},
                     "inv": {"hw": {"model": "M-" + i, "serial": "S" * 999, "ram": 8192, "cores": "bad", "disks": [{"name": "D", "size": 5}, 7], "macs": ["e 1"], "junk": 1},
                             "sw": [{"name": "GIMP 3.0", "ver": "3.0." + i[-1], "by": "G"}, {"name": "ก" * 100, "ver": 5}, {"ver": "no name"}] if i != "PC-3" else [{"name": "Other", "ver": "1"}]}}
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
for port in (PORT, HTTP):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-look-"))
ext = ".exe" if os.name == "nt" else ""
exe = os.path.join(tmp, "server" + ext); shutil.copy(os.path.join(BUILD, "server" + ext), exe)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(tmp, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv = serve()
def call(ck, path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("POST" if body is not None else "GET", path, json.dumps(body) if body is not None else None, {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, None
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.1)
    return False
def login():
    until(lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0)
    call("", "/login", {"password": "test-password", "name": "admin"}); return call.head.get("Set-Cookie", "").split(";")[0]
class PC:                                    # sends its numbers once a second until stop()
    def __init__(self, i):
        self.i, self.on, self.lock, self.asked = i, True, threading.Lock(), []
        self.a = Agent("127.0.0.1", PORT, pin, i, KeyStore(os.path.join(tmp, i), pin), join).connect()
        self.send({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "desk": True, "poll": True, **({} if i == "OLD" else {"look": True})})
        for f in (self.run, self.hear): threading.Thread(target=f, daemon=True).start()
    def hear(self):
        while self.on:
            try: m = json.loads(self.a.ws.recv(1) or "{}")
            except (OSError, ValueError, ConnectionError): return
            if m.get("type") == "look":
                self.asked.append((m["n"], m["what"]))
                if self.i != "MUTE": self.send({"type": "look_ack", "n": m["n"], "ok": True, "data": DATA(self.i)[m["what"]]})
    def send(self, m):
        with self.lock: self.a.ws.send(json.dumps(m))
    def run(self):
        while self.on:
            try: self.send({"type": "metrics", "id": self.i, "ts": int(time.time() * 1000), "os": "linux", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}, "health": HEALTH})
            except OSError: return
            time.sleep(1)
    def stop(self): self.on = False; self.a.close()
def pcs(): return {m["id"]: m for m in call(adm, "/snapshot")[1]["machines"]}
def audit(): return open(os.path.join(tmp, "audit.log"), encoding="utf8").read()
P, real = {}, None
try:
    adm = login(); pin, join = pin_from_args(None, tmp + "/server.crt"), join_key_from_args(None, tmp + "/agents.json")
    # crashes from before this start are read from audit.log
    srv.terminate(); srv.wait()
    day = lambda n: time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(time.time() - n * 86400))
    with open(os.path.join(tmp, "audit.log"), "a") as f: f.write("".join(f"{day(n)}  1.2.3.4  event {k} PC-1: {w}\n" for n, k, w in ((40, "crash", "x"), (9, "crash", "blue screen 0x9f"), (8, "app", "a.exe crashed"), (2, "crash", "x"))))
    srv = serve(); adm = login()
    for i in ("PC-1", "PC-2", "PC-3", "PC-4", "OLD"): P[i] = PC(i)
    until(lambda: len(pcs()) == 5)
    look = lambda i, w: call(adm, "/look", {"id": i, "what": w})
    check("processes and network", look("PC-1", "procs")[1]["data"][0]["name"] == "a<b>" and look("PC-1", "net")[1]["data"]["gateway"] == "10.0.0.1")
    check("wrong ones", [look("PC-1", "x")[0], look("NO", "net")[0], look("OLD", "net")[0]] == [400, 404, 501])
    check("health", until(lambda: pcs()["PC-1"]["health"] == {k: v for k, v in HEALTH.items() if k != "x"}), pcs()["PC-1"]["health"])
    check("crashes of 30 days", (lambda m: (m["crashes"], m["hangs"]) == (2, 1) and abs(m["crash_at"] / 1000 - time.time() + 2 * 86400) < 100)(pcs()["PC-1"]), pcs()["PC-1"])
    P["PC-1"].send({"type": "event", "kind": "app", "what": "b.exe crashed"}); check("one more", until(lambda: pcs()["PC-1"]["hangs"] == 2))
    inv = lambda: {x["id"]: x for x in call(adm, "/inventory")[1]["pcs"]}
    check("inventories come by themselves", until(lambda: len(inv()) == 4, 12) and all(P[i].asked.count((0, "inv")) == 1 for i in ("PC-1", "PC-2")) and not P["OLD"].asked, inv())
    h = inv()["PC-1"]["hw"]; check("checked and cut", h["model"] == "M-PC-1" and len(h["serial"]) == 300 and "cores" not in h and "junk" not in h and h["disks"] == [{"name": "D", "size": 5}, {"name": "", "size": 0}][:1], h)
    d = call(adm, "/inventory/get", {"id": "PC-1"})[1]["data"]; check("its programs", [x["name"] for x in d["sw"]][0] == "GIMP 3.0" and len(d["sw"]) == 2 and set(d["sw"][1]["name"]) == {"ก"}, d["sw"])
    check("asked again", look("PC-1", "inv")[1]["data"]["at"] >= d["at"] and call(adm, "/inventory/get", {"id": "OLD"})[0] == 404)
    f = call(adm, "/inventory/find", {"q": "gimp", "kind": "all"})[1]
    check("who has a program", [x["name"] for x in f["found"]] == ["GIMP 3.0"] and [p["id"] for p in f["found"][0]["pcs"]] == ["PC-1", "PC-2", "PC-4"] and f["none"] == ["PC-3"] and f["unknown"] == ["OLD"], f)
    call(adm, "/group", {"id": "", "name": "R 1", "ids": ["PC-1", "PC-2", "PC-3"]}); until(lambda: call(adm, "/snapshot")[1]["groups"]); gid = call(adm, "/snapshot")[1]["groups"][0]["id"]
    f = call(adm, "/inventory/find", {"q": "GIMP", "kind": "group", "target": gid})[1]; check("in a group", len(f["found"][0]["pcs"]) == 2 and f["none"] == ["PC-3"] and call(adm, "/inventory/find", {"q": "", "kind": "all"})[0] == 400)
    if os.name != "nt": check("inventory.json is the owner's only", os.stat(os.path.join(tmp, "inventory.json")).st_mode & 0o77 == 0)
    # a real one
    ad, home = os.path.join(tmp, "ag"), os.path.join(tmp, "home"); os.mkdir(ad); os.makedirs(home + "/Desktop"); shutil.copy(os.path.join(BUILD, "agent" + ext), ad)
    real = subprocess.Popen([os.path.join(ad, "agent" + ext), "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "REAL", "--join-key", join], cwd=ad, env={**os.environ, "HOME": home}, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    until(lambda: "REAL" in pcs(), 20)
    v = look("REAL", "procs")[1].get("data", []); check("real: processes", len(v) > 3 and all(x["name"] and 0 <= x["cpu"] <= 100 for x in v) and any(x["ram"] > 1 and x["start"] > 1e12 for x in v), v[:3])
    v = look("REAL", "net")[1].get("data", {}); check("real: network", [p["to"] for p in v["pings"]] == ["gateway", "server", "internet"] and v["pings"][1]["got"] > 7 and "ok" in v["dns"], v)
    v = look("REAL", "inv")[1].get("data", {}); check("real: inventory", v["hw"]["cpu"] and v["hw"]["os"] and v["hw"]["ram"] > 500 and len(v["sw"]) > 5, v.get("hw"))
    check("real: health", until(lambda: pcs()["REAL"]["health"].get("up", 0) > 10), pcs()["REAL"])
    # three of the group go without a word, one stays
    for i in ("PC-1", "PC-2", "PC-3"): P[i].stop()
    check("lost at the same time", until(lambda: "event many *: 3 of 6 computers lost the connection within " in audit(), 45) and 'all in group "R 1": PC-1, PC-2, PC-3' in audit(), audit()[-600:])
    check("told once", audit().count("event many") == 1 and any(x["kind"] == "many" for x in call(adm, "/snapshot")[1]["notices"]) and call(adm, "/snapshot")[1]["notify"]["many"] is True)
    call(adm, "/forget", {"id": "PC-4"}); check("removed: gone from the inventory", "PC-4" not in inv())
    check("audit log", "processes of PC-1 looked at" in audit() and "network of OLD looked at (failed)" in audit())
finally:
    if real: real.terminate(); real.wait()
    for x in P.values(): x.stop()
    srv.terminate(); srv.wait()
    if bad: print("left for a look:", tmp)
    else: shutil.rmtree(tmp)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bad > 0)
