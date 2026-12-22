#!/usr/bin/env python3
"""Tests required programs, maintenance suggestions and how the files of the server stay small: a copy of
build/server with made-up agents and made-up past days. macOS and Linux. Needs ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281).
"""
import glob, http.client, json, os, shutil, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1; NOW = int(time.time() * 1000); TODAY = NOW // 86400000
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-comp-")); exe = tmp + "/server"; shutil.copy(BUILD + "/server", exe); os.symlink(os.path.join(BUILD, "..", "dashboard"), tmp + "/dashboard")
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
OS = {"PC-1": "windows", "PC-2": "windows", "PC-3": "windows", "PC-4": "linux", "PC-5": "linux", "PC-6": "windows", "PC-7": "windows"}
sw = lambda *v: {"at": NOW, "hw": {}, "sw": [{"name": n, "ver": x, "by": ""} for n, x in v]}
json.dump({"PC-1": sw(("Google Chrome", "120.0.6099.110")), "PC-2": sw(("Google Chrome", "99.0.1"), ("Google Chrome", "119.9")), "PC-3": sw(("Mozilla Firefox", "121.0")),
           "PC-4": sw(("google-chrome-stable", "1:120.0.6099.110-2"), ("chrome-gnome-shell", "10")), "PC-5": sw(("google-chrome-stable", "1:118.0-1")), "PC-6": sw(("Google Chrome", "unknown"))}, open(tmp + "/inventory.json", "w"))
# day: [day, disk, sum of temperatures, highest, readings, uptime, battery]
d = lambda k, disk=40, t=50, top=60, up=3600, bat=-1: [TODAY - k, disk, t * 100, top, 100, up, bat]
json.dump({"PC-1": [d(k, disk=90 - k) for k in range(20, 0, -1)],                                    # rises one percent a day
           "PC-2": [d(k, disk=50 + (k * 7) % 11) for k in range(20, 0, -1)] ,                         # up and down: nothing
           "PC-3": [d(k, t=84, top=97) for k in range(8, 0, -1)],                                     # hot every day
           "PC-4": [d(k) for k in range(8, 1, -1)] + [d(1, disk=99, t=95, top=105)],                  # one strange day: nothing
           "PC-5": [d(k, t=45) for k in range(30, 7, -1)] + [d(k, t=65, up=40 * 86400, bat=41) for k in range(7, 0, -1)],
           "PC-6": [d(2), d(1)]}, open(tmp + "/wear.json", "w"))
stamp = lambda k: time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(time.time() - k * 86400))
with open(tmp + "/audit.log", "a") as f:
    for k in (9, 5, 5): f.write(f"{stamp(k)}  10.0.0.1  event crash PC-7: was not shut down properly\n")
    for k in range(4): f.write(f"{stamp(3)}  10.0.0.1  event crash PC-6: was not shut down properly\n")
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(tmp + "/log", "a"), stderr=subprocess.STDOUT)
srv = serve(); ck = ""
def call(path, body=None):
    global ck
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("GET" if body is None else "POST", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); x = r.read(); s = r.getheader("Set-Cookie"); c.close()
    if s: ck = s.split(";")[0]
    try: return r.status, json.loads(x)
    except ValueError: return r.status, None
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        try:
            if f(): return True
        except (OSError, KeyError, IndexError, TypeError): pass
        time.sleep(.1)
    return False
login = lambda: until(lambda: call("/login", {"password": "test-password", "name": "admin"})[0] == 200)
class Pc(Agent):
    asked, on = 0, True
    def _handle(self, m):
        if m.get("type") == "look": self.asked += 1; self.ws.send(json.dumps({"type": "look_ack", "n": m["n"], "what": m["what"], "ok": True, "data": {"hw": {}, "sw": [{"name": "Google Chrome", "ver": "121.0"}]}}))
        else: super()._handle(m)
    def run(self):
        at = 0
        while self.on:
            try:
                if time.time() - at > 1: self.ws.send(json.dumps({"type": "metrics", "id": self.aid, "ts": int(time.time() * 1000), "os": OS[self.aid], "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 40}, "net": {"rx_kbps": 1, "tx_kbps": 1}})); at = time.time()
                self.poll()
            except Exception: return
            time.sleep(.03)
P = {}
try:
    check("the server starts", login()); me = call("/me")[1]; store = KeyStore(tmp + "/keys", me["pin"])
    for i in OS:
        p = P[i] = Pc("127.0.0.1", PORT, me["pin"], i, store, me["join_key"]); p.connect()
        p.ws.send(json.dumps({"type": "head", "id": i, "os": OS[i], "core": 4, "ram_tot_mb": 8192, "look": i == "PC-1"})); threading.Thread(target=p.run, daemon=True).start()
    check("computers", until(lambda: len(call("/snapshot")[1]["machines"]) == 7))
    # ---- required programs
    r = call("/comply/rule", {"name": "Chrome", "match": "google chrome", "min": "119.10", "os": "windows"})[1]["rules"][0]
    check("missing, outdated, not readable, not known", (r["ok"], r["n"], r["miss"], [o["id"] for o in r["old"]], r["odd"], r["unknown"]) == (1, 5, ["PC-3"], ["PC-2"], ["PC-6"], ["PC-7"]), r)
    check("of several the newest counts", r["old"][0]["ver"] == "119.9")
    r = call("/comply/rule", {"id": r["id"], "name": "Chrome", "match": "google-chrome", "min": "latest", "os": "linux"})[1]["rules"][0]
    check("the newest in the room, linux versions", (r["ok"], [o["id"] for o in r["old"]], r["old"][0]["min"]) == (1, ["PC-5"], "1:120.0.6099.110-2"), r)
    g = call("/group", {"name": "Row", "ids": ["PC-3", "PC-4"]})[1] or {}
    gid = next(x["id"] for x in call("/snapshot")[1]["groups"]) if until(lambda: call("/snapshot")[1]["groups"], 5) else ""
    r = call("/comply/rule", {"name": "Firefox", "group": gid})[1]["rules"][-1]; check("only of a group, any version", (r["n"], r["ok"], r["miss"]) == (2, 1, ["PC-4"]), r)
    call("/software/item", {"name": "Firefox", "kind": "pkg", "win": "Mozilla.Firefox", "lin": "firefox", "match": "Mozilla Firefox", "mine": "test-password"})
    check("can be installed from the list", bool(call("/comply")[1]["rules"][-1]["item"]))
    check("wrong ones", [call("/comply/rule", x)[0] for x in ({"name": ""}, {"name": "x", "min": "abc"}, {"name": "x", "os": "dos"}, {"name": "x", "group": "nope"}, {"id": "nope", "name": "x"})] == [400, 400, 400, 404, 404])
    check("asked again: a new inventory", call("/comply/ask", {})[1]["n"] == 1 and until(lambda: P["PC-1"].asked > 0) and until(lambda: any(s["ver"] == "121.0" for s in call("/inventory?id=PC-1")[1]["data"]["sw"]) if "data" in (call("/inventory?id=PC-1")[1] or {}) else P["PC-1"].asked > 0))
    check("the file is written later, once", until(lambda: "121.0" in open(tmp + "/inventory.json").read(), 25))
    # ---- maintenance
    w = call("/wear")[1]; by = {p["id"]: {x["k"]: x for x in p["why"]} for p in w["pcs"]}
    check("a disk that fills", by.get("PC-1", {}).get("fills", {}).get("left") in range(7, 12), by.get("PC-1"))
    check("hot every day", by.get("PC-3", {}).get("hot", {}).get("days") == 7, by.get("PC-3"))
    check("hotter than before, battery, never restarted", set(by.get("PC-5", {})) == {"hotter", "bat", "up"} and by["PC-5"]["hotter"]["was"] == 45, by.get("PC-5"))
    check("nothing from one strange day or from ups and downs", "PC-2" not in by and "PC-4" not in by, by)
    check("crashes on several days, not on one", by.get("PC-7", {}).get("crash") == {"k": "crash", "n": 3, "days": 2} and "PC-6" not in by, (by.get("PC-7"), by.get("PC-6")))
    check("too few days are said", w["few"] == ["PC-6"], w["few"])
    for p in P.values(): p.on = False
    srv.terminate(); srv.wait()
    # ---- crashes on different days, and a long log
    with open(tmp + "/audit.log", "a") as f:
        for k in range(340000): f.write(f"{stamp(3)}  admin (127.0.0.1)  watch start PC-{k:07d} and a longer text to fill up the line\n")
    big = os.path.getsize(tmp + "/audit.log"); srv = serve(); login()
    check("a long log: the newest stay, the whole one is kept", big > 32 << 20 and until(lambda: os.path.getsize(tmp + "/audit.log") < 9 << 20) and [os.path.getsize(f) >= big for f in glob.glob(tmp + "/audit-*.log")] == [True] and "PC-0339999" in open(tmp + "/audit.log").read() and open(tmp + "/audit.log").read(20).startswith("20"))
    check("the timeline works on", len(call("/timeline?")[1]["entries"]) > 10)
finally:
    for p in P.values(): p.on = False
    srv.terminate(); srv.wait(); shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
