#!/usr/bin/env python3
"""Tests the timeline and the notifications on a copy of build/server in a temporary folder,
with pretend computers. Needs ports 8080 and 8081 free
(CI_PORT=8280: 8280 and 8281). --keep leaves the server running.
Only the Python standard library is used.
"""
import http.client, json, os, shutil, socket, subprocess, sys, tempfile, threading, time, urllib.parse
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
tmp = tempfile.mkdtemp(prefix="ci-tl-")
exe = os.path.join(tmp, "server"); shutil.copy(os.path.join(BUILD, "server"), exe)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(tmp, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, stdout=subprocess.DEVNULL, check=True)
srv = None; cookie = ""
def call(path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=8)
    c.request("POST" if body is not None else "GET", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": cookie})
    r = c.getresponse(); d = r.read(); c.close()
    return (r.status, json.loads(d) if d else None), dict(r.getheaders())
def api(path, body=None): return call(path, body)[0]
def start():
    global srv, cookie
    srv = subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
    for _ in range(50):
        time.sleep(.2)
        try:
            r, h = call("/login", {"password": "test-password"}); cookie = h.get("Set-Cookie", "").split(";")[0]; return
        except OSError: pass
    raise SystemExit("the server did not start:\n" + open(os.path.join(tmp, "log")).read())
def tl(**q): return api("/timeline?" + urllib.parse.urlencode(q))[1]
def notices(): time.sleep(1.3); return api("/snapshot")[1]["notices"]

class Pc:
    def __init__(self, aid, disk=40):
        self.disk, self.on = disk, True
        self.a = Agent("127.0.0.1", PORT, pin, aid, store, join).connect()
        self.a.ws.send(json.dumps({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "block": True, "locked": False}))
        threading.Thread(target=self.run, daemon=True).start()
    def run(self):
        while self.on:
            try:
                self.a.ws.send(json.dumps({"type": "metrics", "os": "windows", "cpu": 12, "ram": {"per": 30}, "disk": {"per": self.disk}, "net": {"rx_kbps": 3, "tx_kbps": 1}})); self.a.poll()
            except OSError: return
            time.sleep(1)
    def say(self, kind, what="", **more): self.a.ws.send(json.dumps({"type": "event", "kind": kind, "what": what, **more})); time.sleep(.15)
    def end(self): self.on = False; time.sleep(1.1); self.a.ws.close()

try:
    start()
    pin, join = pin_from_args(None, os.path.join(tmp, "server.crt")), join_key_from_args(None, os.path.join(tmp, "agents.json"))
    store = KeyStore(os.path.join(tmp, "keys.json"), pin)
    cookie, was = "", cookie
    check("timeline needs a login", api("/timeline")[0] == 401 and api("/notify", {"kind": "off", "on": False})[0] == 401)
    cookie = was
    a, b = Pc("LAB-1"), Pc("LAB-10", disk=97)
    time.sleep(2.2)
    on = api("/snapshot")[1]["notify"]
    check("which are on at first", on == {"off": True, "restart": True, "crash": True, "storage": True, "uac": True, "login": True, "ask": True, "hand": True, "many": True, "app": False, "offline": False, "block": False}, on)
    n = notices()
    check("full disk: told once", [(x["pc"], x["what"]) for x in n if x["kind"] == "storage"] == [("LAB-10", "97% full")], n)
    now = int(time.time() * 1000)
    a.say("uac", "asked"); a.say("uac", "refused"); a.say("uac", "allowed setup.exe")
    a.say("app", "game.exe crashed")
    a.say("crash", "blue screen 0x9f", at=now - 60000); a.say("crash", "blue screen 0x9f", at=now - 58000)
    b.say("crash", "", at=now - 3 * 86400000)
    a.say("evil", "x"); a.say("off\n2026-01-01 00:00:00  1.2.3.4  login", "x")
    n = [(x["kind"], x["pc"], x["what"]) for x in notices()]
    check("administrator prompt", ("uac", "LAB-1", "asked") in n and ("uac", "LAB-1", "allowed setup.exe") in n and ("uac", "LAB-1", "refused") not in n, n)
    check("a crash is told once", n.count(("crash", "LAB-1", "blue screen 0x9f")) == 1, n)
    check("an old crash is not told", not any(k == "crash" and p == "LAB-10" for k, p, _ in n), n)
    check("a kind that is off is not told", not any(k == "app" for k, _, _ in n), n)
    e = tl(cat="pc")["entries"]
    check("but the timeline has it", any(x["ev"] == "app" and x["pc"] == "LAB-1" and x["what"] == "game.exe crashed" for x in e), e)
    check("unknown kinds are dropped", not any(x["ev"] not in ("storage", "uac", "app", "crash") for x in e), e)
    check("turn on", api("/notify", {"kind": "app", "on": True})[1]["notify"]["app"] is True and api("/notify", {"kind": "x", "on": True})[0] == 400)
    a.say("app", "a\nb.exe stopped responding")
    check("now it is told, on one line", any(x["kind"] == "app" and x["what"] == "a b.exe stopped responding" for x in notices()))
    for _ in range(40): a.say("app", "spam.exe crashed")
    check("a pc cannot fill the log", len(tl(q="spam.exe")["entries"]) <= 20, len(tl(q="spam.exe")["entries"]))
    b.say("off"); b.end()
    a.end()
    api("/login", {"password": "wrong-password"})
    check("wrong password", any(x["kind"] == "login" and x["what"].endswith("127.0.0.1") for x in notices()))
    api("/notify", {"kind": "offline", "on": True}); time.sleep(21)
    n = [(x["kind"], x["pc"]) for x in notices()]
    check("gone without a word: offline", ("offline", "LAB-1") in n, n)
    check("shut down: not offline too", ("off", "LAB-10") in n and ("offline", "LAB-10") not in n, n)
    a = Pc("LAB-1"); time.sleep(2.5)
    check("back again", any(x["ev"] == "on" and x["pc"] == "LAB-1" for x in tl(cat="pc")["entries"]))
    e = tl(pc="LAB-1")["entries"]
    check("one computer: whole names only", e and not any("LAB-10" in x["pc"] + x["what"] for x in e), e[:3])
    check("also what was done to it", any("agent LAB-1 joined" == x["what"] for x in e))
    check("search", [x["cat"] for x in tl(q="SEAT map")["entries"]] == [] and tl(q="notification")["entries"][0]["cat"] == "setup")
    check("bad queries", api("/timeline?before=x")[0] == 400 and api("/timeline?day=2026")[0] == 400 and api("/timeline?before=99999999999999999999")[0] == 400)
    # a long log: 60000 older lines in front
    srv.terminate(); srv.wait()
    p = os.path.join(tmp, "audit.log"); new = open(p, "rb").read()
    with open(p, "wb") as f:
        for i in range(60000): f.write(f"2026-01-{i // 2000 + 1:02d} 10:{i // 60 % 60:02d}:{i % 60:02d}  10.0.0.1  message to PC-{i}: \"สวัสดี {i}\" (done)\n".encode())
        f.write(b"half a line\n\n"); f.write(new)
    start()
    time.sleep(1.5); check("settings stay after a restart", api("/snapshot")[1]["notify"]["app"] is True)
    seen, nxt, pages = [], 0, 0
    while True:
        j = tl(cat="control", **({"before": nxt} if nxt else {})); seen += j["entries"]; nxt = j["next"]; pages += 1
        if not nxt or pages > 700: break
    check("all pages, in order, none twice", [int(x["what"].split("-")[1].split(":")[0]) for x in seen] == list(range(59999, -1, -1)), (len(seen), pages))
    t0 = time.time(); j = tl(day="2026-01-03"); check("one day", len(j["entries"]) == 100 and all(x["t"].startswith("2026-01-03") for x in j["entries"]))
    j = tl(q="message to PC-5:"); check("the oldest is found", len(j["entries"]) == 1 and "สวัสดี 5" in j["entries"][0]["what"], j)
    check("and quickly", time.time() - t0 < 2, time.time() - t0)
    print("all good" if not bad else f"{bad} wrong")
finally:
    if "--keep" in sys.argv: print(tmp, srv.pid)
    else:
        srv.terminate(); srv.wait(); shutil.rmtree(tmp)
sys.exit(bool(bad))
