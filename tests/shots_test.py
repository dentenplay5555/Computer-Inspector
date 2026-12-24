#!/usr/bin/env python3
"""Tests screenshots: a copy of build/server with made-up agents. macOS and Linux. Needs ports 8080 and 8081 free
(CI_PORT=8280: 8280 and 8281). The picture of a real screen is not tested here: see docs/to-test.md.
"""
import http.client, json, os, shutil, socket, struct, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-shot-")); exe = tmp + "/server"; shutil.copy(BUILD + "/server", exe); os.symlink(os.path.join(BUILD, "..", "dashboard"), tmp + "/dashboard")
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
srv = subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(tmp + "/log", "w"), stderr=subprocess.STDOUT)
ck = ""
def call(path, body=None):
    global ck
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("GET" if body is None else "POST", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); s = r.getheader("Set-Cookie"); c.close()
    if s: ck = s.split(";")[0]
    try: return r.status, json.loads(d)
    except ValueError: return r.status, d
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        try:
            if f(): return True
        except OSError: pass
        time.sleep(.1)
    return False
PIC = lambda a: b"\xff\xd8" + a.encode() * 100 + b"\xff\xd9"
class Pc(Agent):
    asked, tells, how, shot = 0, [], "ok", True
    def _handle(self, m):
        if m.get("type") != "shot": return super()._handle(m)
        self.asked += 1; self.tells = self.tells + [m["tell"]]; now[0] += 1; top[0] = max(top[0], now[0])
        n = m["n"]
        if self.how == "ok": self.ws.send_bin(b"P" + struct.pack(">Q", n) + PIC(self.aid))
        elif self.how == "no": self.ws.send(json.dumps({"type": "shot_no", "n": n, "why": "no picture"}))
        elif self.how == "junk": self.ws.send_bin(b"P" + struct.pack(">Q", n) + b"not a picture"); self.ws.send_bin(b"P" + struct.pack(">Q", n + 999) + PIC("x")); self.ws.send(json.dumps({"type": "shot_no", "n": n, "why": "junk"}))
        now[0] -= 1
now, top, stop = [0], [0], False
def run(p):
    while not stop:
        try: p.poll()
        except Exception: return
        time.sleep(.02)
def job(body, take=True):
    s, j = call("/shot", body)
    if s != 200: return s, j
    pics, got, end = {}, [], time.time() + 12
    while time.time() < end:
        st = call("/shot/get", {"id": j["id"], "got": got})[1]["pcs"]; got = []
        for pc, x in st.items():
            if x["st"] == 2 and take: pics[pc] = call("/shot/pic", {"id": j["id"], "pc": pc})[1]; got.append(pc)
        if not any(x["st"] < 2 for x in st.values()) and not got: break
        if not take and sum(x["st"] == 2 for x in st.values()) >= 16: time.sleep(1.5); st = call("/shot/get", {"id": j["id"]})[1]["pcs"]; break
        time.sleep(.05)
    return j["id"], pics, st
try:
    check("the server starts", until(lambda: call("/login", {"password": "test-password", "name": "admin"})[0] == 200))
    me = call("/me")[1]; store = KeyStore(tmp + "/keys", me["pin"]); pcs = {}
    for i in range(24):
        p = pcs[f"PC-{i:02d}"] = Pc("127.0.0.1", PORT, me["pin"], f"PC-{i:02d}", store, me["join_key"]); p.connect()
        p.ws.send(json.dumps({"type": "head", "id": p.aid, "os": "linux", "core": 4, "ram_tot_mb": 8192, "shot": i != 23}))
        p.ws.send(json.dumps({"type": "metrics", "id": p.aid, "ts": int(time.time() * 1000), "os": "linux", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}}))
        threading.Thread(target=run, args=(p,), daemon=True).start()
    check("24 computers", until(lambda: len(call("/snapshot")[1]["machines"]) == 24), len(call("/snapshot")[1]["machines"]))
    i, pics, st = job({"id": "PC-01"})
    check("one computer", pics == {"PC-01": PIC("PC-01")} and pcs["PC-01"].tells == [True] and sum(p.asked for p in pcs.values()) == 1)
    check("gone when it is over", call("/shot/end", {"id": i})[0] == 200 and call("/shot/get", {"id": i})[0] == 404)
    i, pics, st = job({"ids": ["PC-02", "PC-03", "nobody"], "tell": False}); call("/shot/end", {"id": i})
    check("selected ones, without telling", set(pics) == {"PC-02", "PC-03"} and pcs["PC-02"].tells == [False] and "without telling" in open(tmp + "/audit.log").read())
    pcs["PC-05"].how, pcs["PC-06"].how = "no", "junk"
    i, pics, st = job({"all": True}); call("/shot/end", {"id": i})
    check("the whole room, and why not", len(pics) == 21 and all(pics[p] == PIC(p) for p in pics) and st["PC-05"]["why"] == "no picture" and st["PC-06"]["why"] == "junk" and st["PC-23"]["why"] == "old", (len(pics), st))
    b4 = sum(p.asked for p in pcs.values()); i, pics, st = job({"all": True}, take=False); n = sum(p.asked for p in pcs.values()) - b4
    check("no more are asked while the browser fetches nothing", n <= 18 and sum(x["st"] == 0 for x in st.values()) >= 5, n)
    more = [call("/shot", {"id": "PC-01"})[0] for _ in range(5)]
    check("not too many at once", more.count(200) == 3 and more[-1] == 429, more)
    check("wrong ones", call("/shot", {})[0] == 400 and call("/shot", {"id": "nobody"})[0] == 404 and call("/shot/pic", {"id": i, "pc": "nobody"})[0] == 404)
    c, ck = ck, ""; s = call("/shot/get", {"id": i})[0]; ck = c
    check("only signed in", s == 401)
finally:
    stop = True; srv.terminate(); srv.wait(); shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
