#!/usr/bin/env python3
"""Tests the assistance queue and incidents: a copy of build/server with made-up agents. macOS and Linux.
Needs ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281).
"""
import http.client, json, os, shutil, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-case-")); exe = tmp + "/server"; shutil.copy(BUILD + "/server", exe); os.symlink(os.path.join(BUILD, "..", "dashboard"), tmp + "/dashboard")
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(tmp + "/log", "a"), stderr=subprocess.STDOUT)
srv = serve()
def call(ck, path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("GET" if body is None else "POST", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); call.ck = (r.getheader("Set-Cookie") or "").split(";")[0]; c.close()
    try: return r.status, json.loads(d)
    except ValueError: return r.status, None
def login(name, pw="test-password"): s = call("", "/login", {"password": pw, "name": name})[0]; return call.ck if s == 200 else ""
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        try:
            if f(): return True
        except (OSError, KeyError, IndexError, TypeError): pass
        time.sleep(.1)
    return False
class Pc(Agent):
    desk, acks, on = None, {}, True
    def _handle(self, m):
        if m.get("type") == "desk": self.desk = m
        elif m.get("type") == "ask_ack": self.acks = {**self.acks, m["n"]: m.get("why", "")}
        else: super()._handle(m)
    def hand(self, on, text=""):
        self.k = getattr(self, "k", 0) + 1; self.ws.send(json.dumps({"type": "hand", "n": self.k, "on": on, "text": text})); return until(lambda: self.k in self.acks)
    def metrics(self): self.ws.send(json.dumps({"type": "metrics", "id": self.aid, "ts": int(time.time() * 1000), "os": "linux", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}}))
    def run(self):
        at = 0
        while self.on:
            try:
                if time.time() - at > 1: self.metrics(); at = time.time()
                self.poll()
            except Exception: return
            time.sleep(.03)
P = {}
def start(ids):
    for i in ids:
        p = P[i] = Pc("127.0.0.1", PORT, me["pin"], i, store, me["join_key"]); p.connect()
        p.ws.send(json.dumps({"type": "head", "id": i, "os": "linux", "core": 4, "ram_tot_mb": 8192, "desk": True})); threading.Thread(target=p.run, daemon=True).start()
def halt(ids):
    for i in ids: P[i].on = False
    time.sleep(.1)
    for i in ids:
        try: P[i].close()
        except Exception: pass
snap = lambda ck=None: call(ck or adm, "/snapshot")[1]
queue = lambda: snap()["help"]
try:
    check("the server starts", until(lambda: login("admin")))
    adm = login("admin"); me = call(adm, "/me")[1]; store = KeyStore(tmp + "/keys", me["pin"])
    for n, r in (("kru-a", "teacher"), ("kru-b", "teacher"), ("it-c", "staff")):
        check(f"account {n}", call(adm, "/users/add", {"name": n, "role": r, "password": "test-pass-1234", "mine": "test-password"})[0] == 200)
    ta, tb, it = (login(n, "test-pass-1234") for n in ("kru-a", "kru-b", "it-c"))
    ids = [f"A-{i:02d}" for i in range(1, 7)] + ["B-01"]; start(ids)
    check("computers", until(lambda: len([m for m in snap()["machines"] if m["status"] != "offline"]) == 7))
    call(adm, "/chat/on", {"on": True}); until(lambda: all(P[i].desk and P[i].desk["chat"] for i in ids))

    # ---- the queue
    for i, w in (("A-01", "printer\ndoes not work"), ("A-02", ""), ("A-03", "x" * 900)): P[i].hand(True, w); time.sleep(.05)
    check("three wait, the first one first", until(lambda: [q["pcs"][0] for q in queue()] == ["A-01", "A-02", "A-03"]), queue())
    q = queue(); check("with their question", q[0]["text"] == "printer does not work" and q[0]["st"] == "wait" and len(q[2]["text"]) <= 200)
    check("the student sees the place", until(lambda: P["A-03"].desk["help"]["before"] == 2 and P["A-01"].desk["help"]["before"] == 0))
    P["A-01"].hand(True); check("one for each computer", len(queue()) == 3)
    a = q[0]; s, r = call(ta, "/help/set", {"id": a["id"], "upd": a["upd"], "st": "assigned", "owner": "kru-a"})
    check("a teacher takes it", s == 200 and r["item"]["owner"] == "kru-a" and r["item"]["st"] == "assigned")
    s, r = call(tb, "/help/set", {"id": a["id"], "upd": a["upd"], "st": "assigned", "owner": "kru-b"})
    check("the second one is told", s == 409 and r["item"]["owner"] == "kru-a", (s, r))
    check("students see who comes, and move up", until(lambda: P["A-01"].desk["help"]["owner"] == "kru-a" and P["A-03"].desk["help"]["before"] == 1))
    check("given to another", call(ta, "/help/set", {"id": a["id"], "owner": "kru-b", "note": "needs toner"})[0] == 200 and call(ta, "/help/set", {"id": a["id"], "owner": "nobody"})[0] == 404)
    r = call(tb, "/help/set", {"id": a["id"], "st": "helping"})[1]["item"]; check("being helped", r["begun"] >= r["at"] and until(lambda: P["A-01"].desk["help"]["st"] == "helping"))
    check("resolved: the hand is down", call(tb, "/help/set", {"id": a["id"], "st": "done"})[0] == 200 and until(lambda: not P["A-01"].desk["hand"] and "help" not in P["A-01"].desk) and until(lambda: len(queue()) == 2))
    ev = call(ta, "/help/get", {"id": a["id"]})[1]["item"]["evs"]; check("what happened is kept", [e["what"] for e in ev] == ["wait", "assigned", "owner", "note", "helping", "done"] or sorted(e["what"] for e in ev) == sorted(["wait", "assigned", "owner", "owner", "note", "helping", "done"]), ev)
    check("a closed one stays closed", call(ta, "/help/set", {"id": a["id"], "st": "wait"})[0] == 409 and call(ta, "/help/set", {"id": q[1]["id"], "st": "nonsense"})[0] == 400)
    P["A-02"].hand(False); check("the student lowers it", until(lambda: len(queue()) == 1) and any(x["st"] == "gone" for x in call(ta, "/help")[1]["closed"]))
    srv.terminate(); srv.wait(); halt(ids); srv = serve(); until(lambda: login("admin")); adm = login("admin"); ta, it = login("kru-a", "test-pass-1234"), login("it-c", "test-pass-1234"); start(ids)
    check("after a restart it still waits, with the hand up", until(lambda: [q["pcs"][0] for q in queue()] == ["A-03"] and P["A-03"].desk["hand"] and snap()["chat"]["pcs"]["A-03"]["hand"] > 0))
    check("all hands down", call(ta, "/chat/hand", {"all": True})[0] == 200 and until(lambda: not queue() and not P["A-03"].desk["hand"]))

    # ---- incidents
    s, r = call(it, "/incident", {"title": "Projector", "text": "no picture", "ids": ["B-01"]}); own = r["item"]
    check("somebody writes one down", s == 200 and own["by"] == "it-c" and own["st"] == "open" and own["pcs"] == ["B-01"] and call(it, "/incident", {"title": " "})[0] == 400)
    until(lambda: snap()["incidents"]); check("teachers do not get them", "incidents" not in snap(ta) and call(ta, "/incidents")[0] == 403 and call(ta, "/incident/get", {"id": own["id"]})[0] == 403 and call(it, "/incident/set", {"id": own["id"], "owner": "kru-a"})[0] == 404)
    for x in ({"st": "ack", "owner": "it-c"}, {"st": "work"}, {"st": "done", "note": "cable"}): s, r = call(it, "/incident/set", {"id": own["id"], **x})
    check("acknowledged, investigated, resolved", s == 200 and r["item"]["st"] == "done" and r["item"]["evs"][-1]["text"] == "cable" and until(lambda: not snap()["incidents"]))
    check("opened again", call(it, "/incident/set", {"id": own["id"], "st": "open"})[1]["item"]["done"] == 0); call(it, "/incident/set", {"id": own["id"], "st": "done"})
    halt(ids[:6]); grp = lambda: [i for i in snap()["incidents"] if i["kind"] == "group_offline"]
    check("a group alert becomes one", until(lambda: len(grp()) == 1 and len(grp()[0]["pcs"]) >= 5, 40), snap()["alerts"])
    start(ids[:6]); check("its cause ends, it stays open", until(lambda: grp()[0]["clear"] > 0, 40) and grp()[0]["st"] == "open")
    srv.terminate(); srv.wait(); halt(ids); f = tmp + "/incidents.json"; j = json.load(open(f))
    for x in j:
        if not x["done"]: x["clear"] -= 11 * 60000
    json.dump(j, open(f, "w")); srv = serve(); until(lambda: login("admin")); adm = login("admin")
    check("nobody took it: closed by itself", until(lambda: not snap()["incidents"], 15) and any(x["kind"] == "group_offline" and x["st"] == "done" for x in call(adm, "/incidents")[1]["closed"]))
    log = open(tmp + "/audit.log").read(); check("in the timeline", all(x in log for x in ("help for A-01: assigned, kru-a", 'incident "Projector" created', "incident: group_offline in group")))
finally:
    halt(P); srv.terminate(); srv.wait(); shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
