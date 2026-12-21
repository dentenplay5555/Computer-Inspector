#!/usr/bin/env python3
"""Tests class sessions and their reports: a copy of build/server and made-up agents. Needs ports 8080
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
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
for port in (PORT, HTTP):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-lesson-"))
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
        self.i, self.on, self.lock = i, True, threading.Lock()
        self.a = Agent("127.0.0.1", PORT, pin, i, KeyStore(os.path.join(tmp, i), pin), join).connect()
        self.send({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "desk": True, "poll": True})
        threading.Thread(target=self.run, daemon=True).start()
    def send(self, m):
        with self.lock: self.a.ws.send(json.dumps(m))
    def run(self):
        while self.on:
            try: self.send({"type": "metrics", "id": self.i, "ts": int(time.time() * 1000), "os": "linux", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}})
            except OSError: return
            time.sleep(1)
    def stop(self): self.on = False; self.a.close()
def now(): return call(adm, "/snapshot")[1].get("lesson")
def pcs(): return {m["id"]: m["status"] for m in call(adm, "/snapshot")[1]["machines"]}
def audit(): return open(os.path.join(tmp, "audit.log"), encoding="utf8").read()
P = {}
try:
    adm = login(); pin, join = pin_from_args(None, tmp + "/server.crt"), join_key_from_args(None, tmp + "/agents.json")
    for i in ("PC-1", "PC-2", "PC-3", "PC-9"): P[i] = PC(i)
    until(lambda: len(pcs()) == 4)
    P["PC-3"].stop(); time.sleep(1.5)            # known, but not there
    g = call(adm, "/group", {"id": "", "name": "2/1", "ids": ["PC-1", "PC-2", "PC-3"]})[1]
    gid = g.get("id") or call(adm, "/snapshot")[1]["groups"][0]["id"]
    check("none at first", now() is None and call(adm, "/lessons")[1]["lessons"] == [] and call(adm, "/lesson/end", {})[0] == call(adm, "/lesson/pause", {"on": True})[0] == 409)
    check("wrong ones", [call(adm, "/lesson/start", x)[1]["error"] for x in ({"name": " ", "kind": "all"}, {"name": "x" * 61, "kind": "all"}, {"name": "x", "kind": "group", "target": "g99"}, {"name": "x", "kind": "pc", "target": "PC-1"})] == ["no name", "too long", "unknown group", "unknown group"])
    r = call(adm, "/lesson/start", {"name": "คอมพิวเตอร์ ม.2/1", "kind": "group", "target": gid})
    check("start", r[0] == 200 and until(lambda: (now() or {}).get("came") == 2) and now()["of"] == 3, now())
    check("one at a time", call(adm, "/lesson/start", {"name": "y", "kind": "all"})[1]["error"] == "open")
    call(adm, "/chat/on", {"on": True}); time.sleep(.5)
    for i in ("PC-1", "PC-9"): P[i].send({"type": "hand", "n": 1, "on": True})
    check("a raised hand, only of this class", until(lambda: now()["hands"] == 1) and not time.sleep(1) and now()["hands"] == 1, now())
    call(adm, "/poll", {"q": "2+2?", "opts": ["3", "4"], "all": True}); pid = call(adm, "/polls")[1]["polls"][0]["id"]
    P["PC-1"].send({"type": "vote", "n": 2, "p": pid, "i": 1}); until(lambda: call(adm, "/polls")[1]["polls"][0]["sums"] == [0, 1]); call(adm, "/poll/end", {"id": pid})
    check("a poll", until(lambda: now()["polls"] == 1), now())
    P["PC-2"].stop(); check("a disconnection", until(lambda: now()["drops"] == 1, 5), now())
    P["PC-2"] = PC("PC-2"); until(lambda: now()["ms"] and not time.sleep(2.5))
    check("pause", call(adm, "/lesson/pause", {"on": True})[0] == 200 and until(lambda: now()["paused"] is True))
    a = now()["ms"]; P["PC-2"].stop(); time.sleep(2.5)
    check("no time and no disconnection while paused", now()["ms"] == a and now()["drops"] == 1, (a, now()))
    call(adm, "/control", {"id": "PC-1", "action": "message", "text": "x"}); check("saved soon", until(lambda: "message to PC-1" in open(os.path.join(tmp, "lessons.json"), encoding="utf8").read(), 7))
    srv.terminate(); srv.wait(); srv = serve(); adm = login()
    check("it goes on after a restart of the server", until(lambda: (now() or {}).get("paused") is True), now())
    check("resume", call(adm, "/lesson/pause", {"on": False})[0] == 200 and until(lambda: now()["ms"] > a), now())
    r = call(adm, "/lesson/end", {}); l = r[1]["lesson"]
    check("the report", r[0] == 200 and l["name"] == "คอมพิวเตอร์ ม.2/1" and l["by"] == "admin" and l["end"] > l["start"] and set(l["pcs"]) == {"PC-1", "PC-2", "PC-3"}, l)
    q = l["pcs"]; check("who was there", q["PC-3"]["first"] == 0 and q["PC-1"]["ms"] > 3000 and q["PC-1"]["hands"] == 1 and q["PC-2"]["drops"] == 1 and len(q["PC-2"]["away"]) == 1, q)
    check("poll and actions", l["polls"][0]["sums"] == [0, 1] and any("message to PC-1" in x["what"] for x in l["acts"]) and all(x["by"] == "admin" and "class session" not in x["what"] for x in l["acts"]), l["acts"])
    check("over", until(lambda: now() is None) and [x["id"] for x in call(adm, "/lessons")[1]["lessons"]] == [l["id"]] and call(adm, "/lesson/get", {"id": l["id"]})[1]["lesson"] == l)
    if os.name != "nt": check("lessons.json is the owner's only", os.stat(os.path.join(tmp, "lessons.json")).st_mode & 0o77 == 0)
    check("deleted", call(adm, "/lesson/delete", {"id": l["id"]})[0] == 200 and call(adm, "/lessons")[1]["lessons"] == [] and call(adm, "/lesson/get", {"id": l["id"]})[0] == 404)
    check("audit log", all(x in audit() for x in ('class session "คอมพิวเตอร์ ม.2/1" started for group "2/1"', "paused", "resumed", "ended", "report of the class session")))
finally:
    for x in P.values(): x.stop()
    srv.terminate(); srv.wait()
    if bad: print("left for a look:", tmp)
    else: shutil.rmtree(tmp)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bad > 0)
