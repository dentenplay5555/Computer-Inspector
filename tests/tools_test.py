#!/usr/bin/env python3
"""Tests maintenance mode, bookmarks and class templates: a copy of build/server, made-up agents
and the real agent (commands only, nothing opens on the screen). Needs ports 8080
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
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-tools-"))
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
class PC:                                    # sends its numbers, keeps the commands it got
    def __init__(self, i):
        self.i, self.on, self.lock, self.got, self.disk = i, True, threading.Lock(), [], 10
        self.a = Agent("127.0.0.1", PORT, pin, i, KeyStore(os.path.join(tmp, i), pin), join).connect()
        self.send({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "desk": True, "poll": True, "block": True, "focus": ""})
        for f in (self.run, self.read): threading.Thread(target=f, daemon=True).start()
    def send(self, m):
        with self.lock: self.a.ws.send(json.dumps(m))
    def run(self):
        while self.on:
            try: self.send({"type": "metrics", "id": self.i, "ts": int(time.time() * 1000), "os": "linux", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": self.disk}, "net": {"rx_kbps": 1, "tx_kbps": 1}})
            except OSError: return
            time.sleep(1)
    def read(self):
        while self.on:
            try: m = json.loads(self.a.ws.recv(1) or "{}")
            except TimeoutError: continue
            except (OSError, ValueError): return
            if m.get("type") != "control": continue
            self.got.append((m["action"], m.get("text", "")))
            old = self.i == "PC-4" and m["action"] == "bookmark"      # an agent from before bookmarks
            self.send({"type": "control_ack", "n": m["n"], "ok": not old, **({"why": "unknown action"} if old else {}), "programs": [{"name": "x", "say": "", "waits": False, "code": 0}]})
    def marks(self): return [json.loads(t) for a, t in self.got if a == "bookmark"]
    def stop(self): self.on = False; self.a.close()
def snap(c=None): return call(c or adm, "/snapshot")[1]
def pc(i): return next(m for m in snap()["machines"] if m["id"] == i)
def err(path, body, c=None): r = call(c or adm, path, body); return r[0] if r[0] == 200 else r[1].get("error")
def audit(): return open(os.path.join(tmp, "audit.log"), encoding="utf8").read()
P, real = {}, None
try:
    adm = login(); pin, join = pin_from_args(None, tmp + "/server.crt"), join_key_from_args(None, tmp + "/agents.json")
    for i in ("PC-1", "PC-2", "PC-3", "PC-4"): P[i] = PC(i)
    until(lambda: len(snap()["machines"]) == 4)
    call(adm, "/group", {"id": "", "name": "2/1", "ids": ["PC-1", "PC-2"]}); until(lambda: snap()["groups"]); gid = snap()["groups"][0]["id"]
    call(adm, "/users/add", {"name": "kru", "role": "teacher", "password": "password-1", "mine": "test-password"})
    r = call("", "/login", {"name": "kru", "password": "password-1"}); tea = call.head.get("Set-Cookie", "").split(";")[0]
    # ---- maintenance
    check("nobody at first", all(m["maint"] is None for m in snap()["machines"]))
    check("wrong ones", [err("/maint", x) for x in ({"id": "PC-1"}, {"id": "PC-8", "on": True}, {"id": "PC-1", "on": True, "text": "x" * 201})] == ["needs \"on\"", "unknown id", "too long"])
    check("on", err("/maint", {"ids": ["PC-2", "PC-3"], "on": True, "text": "กำลังติดตั้งโปรแกรม"}) == 200 and until(lambda: pc("PC-2")["maint"] == pc("PC-3")["maint"] == "กำลังติดตั้งโปรแกรม") and pc("PC-1")["maint"] is None)
    check("not for teachers", call(tea, "/maint", {"id": "PC-2", "on": False})[0] == 403 and pc("PC-2")["maint"])
    r = call(adm, "/control", {"group": gid, "action": "message", "text": "hello"})[1]
    check("a group's command skips it", r["done"] == ["PC-1"] and not P["PC-2"].got, r)
    time.sleep(2.2)
    r = call(adm, "/control", {"all": True, "action": "message", "text": "hello"})[1]
    check("one for all of them too", sorted(r["done"]) == ["PC-1", "PC-4"], r)
    time.sleep(2.2)
    check("on its own it can be controlled", call(adm, "/control", {"id": "PC-2", "action": "message", "text": "you"})[0] == 200 and P["PC-2"].got == [("message", "you")])
    time.sleep(2.2)
    check("chosen by hand too", sorted(call(adm, "/control", {"ids": ["PC-2", "PC-1"], "action": "message", "text": "both"})[1]["done"]) == ["PC-1", "PC-2"])
    P["PC-3"].disk = P["PC-4"].disk = 99
    until(lambda: any(n["pc"] == "PC-4" for n in snap()["notices"]), 15)
    check("no notification about it", {n["pc"] for n in snap()["notices"] if n["kind"] == "storage"} == {"PC-4"}, snap()["notices"])
    check("over", err("/maint", {"id": "PC-3", "on": False}) == 200 and until(lambda: pc("PC-3")["maint"] is None))
    # ---- bookmarks
    check("wrong bookmarks", [err("/bookmark", x) for x in ({"name": " ", "kind": "app", "what": "x"}, {"name": "x", "kind": "exe", "what": "x"}, {"name": "x", "kind": "app", "what": " "}, {"name": "x", "kind": "site", "what": "file:///etc/passwd"}, {"name": "x", "kind": "cmd", "what": "a\nb"}, {"id": "k9", "name": "x", "kind": "cmd", "what": "a"})] == ["no name", "bad kind", "empty", "bad site", "one line", "unknown"])
    a = call(adm, "/bookmark", {"name": "Scratch", "kind": "site", "what": "https://scratch.mit.edu", "teach": True})[1]["id"]
    b = call(adm, "/bookmark", {"name": "Say", "kind": "cmd", "what": "echo secret-line"})[1]["id"]
    until(lambda: len(snap()["marks"]) == 2)
    check("teachers see only theirs, without what it runs", snap(tea)["marks"] == [{"id": a, "name": "Scratch", "kind": "site", "teach": True}] and "secret-line" not in json.dumps(snap(tea)), snap(tea)["marks"])
    check("teachers cannot change them", [call(tea, "/bookmark", {"id": a, "name": "x", "kind": "cmd", "what": "x"})[0], call(tea, "/bookmark/delete", {"id": a})[0]] == [403, 403])
    check("a teacher runs one of theirs", err("/bookmark/run", {"id": a, "pc": "PC-1"}, tea) == 200 and P["PC-1"].marks() == [{"kind": "site", "what": "https://scratch.mit.edu"}])
    check("and no other", err("/bookmark/run", {"id": b, "pc": "PC-1"}, tea) == "unknown" and len(P["PC-1"].marks()) == 1)
    r = call(adm, "/bookmark/run", {"id": b, "all": True})[1]
    check("on all of them", [x["id"] for x in r["done"]] == ["PC-1", "PC-3"] and [(x["id"], x["status"]) for x in r["failed"]] == [("PC-4", 501)], r)
    check("to nobody", err("/bookmark/run", {"id": b}) not in (200, "unknown") and err("/bookmark/run", {"id": b, "ids": ["PC-8"]}) == "unknown id")
    # ---- the real agent, commands only
    ad, home = os.path.join(tmp, "real"), os.path.join(tmp, "home"); os.makedirs(ad); os.makedirs(home)
    shutil.copy(os.path.join(BUILD, "agent" + ext), ad)
    real = subprocess.Popen([os.path.join(ad, "agent" + ext), "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "REAL", "--join-key", join], cwd=ad, env={**os.environ, "HOME": home}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
    check("the real agent comes", until(lambda: any(m["id"] == "REAL" for m in snap()["machines"]), 20))
    def run(what, kind="cmd"):
        k = call(adm, "/bookmark", {"name": "t", "kind": kind, "what": what})[1]["id"]
        r = call(adm, "/bookmark/run", {"id": k, "pc": "REAL"})[1]; call(adm, "/bookmark/delete", {"id": k}); return (r["done"] or r["failed"])[0]
    if hasattr(os, "geteuid") and os.geteuid() == 0:
        check("nothing runs as root", run("echo hi").get("why", "").startswith("the agent runs as root"))
    else:
        r = run('echo "one two" && echo ไทย'); check("what it says", r.get("say", "").strip() == "one two\nไทย" and r["code"] == 0 and not r["waits"], r)
        r = run("echo no >&2; exit 3"); check("its end and its errors", r.get("code") == 3 and r["say"].strip() == "no", r)
        r = run("echo first; sleep 4; echo done > late"); check("a long one goes on", r.get("waits") is True and "first" in r["say"], r)
        check("until it is done", until(lambda: any("late" in f for _, _, f in os.walk(tmp)), 8))
        r = run("yes 0123456789 | head -c 100000"); check("only the end of a lot", len(r["say"]) == 2000, len(r.get("say", "")))
    r = run("No Such Program 123", "app"); check("a program that is not there", r.get("status") == 502 and r["why"] == "not installed", r)
    # ---- class templates
    bl = call(adm, "/blocklist", {"id": "", "name": "Games", "kind": "all", "target": "", "apps": ["steam"], "sites": [], "on": False})
    fo = call(adm, "/focus", {"id": "", "name": "Exam", "kind": "group", "target": gid, "apps": ["firefox"], "sites": [], "mins": 0})
    until(lambda: snap()["blocklists"] and snap()["focus"]); bid, fid = snap()["blocklists"][0]["id"], snap()["focus"][0]["id"]
    T = {"name": "ม.2/1", "kind": "group", "target": gid, "lists": [bid, "b99"], "focus": fid, "marks": [a, b, "k99"], "text": "สวัสดี", "chat": True}
    check("wrong templates", [err("/template", {**T, **x}) for x in ({"name": ""}, {"kind": "pc"}, {"target": "g99"}, {"id": "t9"})] == ["no name", "unknown group", "unknown group", "unknown"])
    r = call(tea, "/template", T); tid = r[1]["id"]
    check("a teacher makes one, unknown parts are left out", r[0] == 200 and until(lambda: snap()["templates"]) and snap()["templates"][0]["lists"] == [bid] and snap()["templates"][0]["marks"] == [a, b], snap()["templates"])
    state = lambda: (snap()["blocklists"][0]["on"], snap()["focus"][0]["on"], snap()["chat"]["on"])
    check("all off before", state() == (False, False, False), state())
    P["PC-1"].got.clear(); P["PC-2"].got.clear()
    check("unknown template", err("/lesson/start", {"name": "x", "kind": "all", "template": "t9"}) == "unknown template" and snap()["lesson"] is None)
    check("a class with it", err("/lesson/start", {"name": "x", "kind": "group", "target": gid, "template": tid}, tea) == 200 and until(lambda: state() == (True, True, True)), state())
    check("its bookmarks and message", P["PC-1"].marks() == [{"kind": "site", "what": "https://scratch.mit.edu"}] and ("message", "สวัสดี") in P["PC-1"].got, P["PC-1"].got)
    check("not where somebody works on it", not P["PC-2"].got, P["PC-2"].got)
    srv.terminate(); srv.wait(); srv = serve(); adm = login()
    check("kept over a restart", until(lambda: snap().get("lesson") and snap()["templates"] and len(snap()["marks"]) == 2) and state() == (True, True, True) and json.load(open(tmp + "/machines.json"))["maint"]["PC-2"]["text"] == "กำลังติดตั้งโปรแกรม")
    check("all off at the end", call(adm, "/lesson/end", {})[0] == 200 and until(lambda: state() == (False, False, False)), state())
    call(adm, "/blocklist/run", {"id": bid, "on": True}); until(lambda: state()[0])
    call(adm, "/lesson/start", {"name": "x", "kind": "group", "target": gid, "template": tid}); until(lambda: state() == (True, True, True)); call(adm, "/lesson/end", {})
    check("what was on before stays on", until(lambda: state() == (True, False, False)), state())
    check("a deleted bookmark leaves the template", call(adm, "/bookmark/delete", {"id": b})[0] == 200 and until(lambda: snap()["templates"][0]["marks"] == [a]))
    check("template deleted", call(adm, "/template/delete", {"id": tid})[0] == 200 and err("/template/delete", {"id": tid}) == "unknown" and until(lambda: snap()["templates"] == []))
    log = audit(); check("all of it is in the log", all(x in log for x in ("maintenance on for PC-2, PC-3: กำลังติดตั้งโปรแกรม", 'bookmark "Say" saved: cmd echo secret-line', 'start of bookmark "Scratch" on PC-1: 1 of 1 done', 'class template "ม.2/1" saved', 'the class session is over')))
finally:
    for p in P.values(): p.stop()
    if real: real.terminate(); real.wait()
    srv.terminate(); srv.wait()
    if bad: print(open(os.path.join(tmp, "log"), errors="replace").read()[-1500:])
    shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bad > 0)
