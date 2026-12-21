#!/usr/bin/env python3
"""Tests showing the teacher's screen to the students: a copy of build/server, a made-up browser
and made-up agents (nothing opens on the screen). Needs ports 8080 and 8081 free (CI_PORT=8280:
8280 and 8281). Only the Python standard library is used.
"""
import http.client, json, os, shutil, socket, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, WS, Agent, KeyStore, pin_from_args, join_key_from_args
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
for port in (PORT, HTTP):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-share-"))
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
class PC:                                    # shows pictures like the real agent
    def __init__(self, i, show=True, slow=0.0, st="on", why=""):
        self.i, self.on, self.lock, self.got, self.said, self.slow, self.st, self.why = i, True, threading.Lock(), [], [], slow, st, why
        self.a = Agent("127.0.0.1", PORT, pin, i, KeyStore(os.path.join(tmp, i), pin), join).connect(); self.a.ws.binary = True
        self.send({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "show": show})
        for f in (self.run, self.read): threading.Thread(target=f, daemon=True).start()
    def send(self, m):
        with self.lock: self.a.ws.send(json.dumps(m))
    def run(self):
        while self.on:
            try: self.send({"type": "metrics", "id": self.i, "ts": int(time.time() * 1000), "os": "linux", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}})
            except OSError: return
            time.sleep(1)
    def read(self):
        while self.on:
            try: m = self.a.ws.recv(1)
            except TimeoutError: continue
            except (OSError, ValueError): return
            if not m: continue
            if isinstance(m, bytes):
                if m[:1] != b"H": continue
                self.got.append(m[5:]); time.sleep(self.slow); self.send({"type": "show_ack", "n": int.from_bytes(m[1:5], "big")}); continue
            m = json.loads(m)
            if m.get("type") != "show": continue
            self.said.append(m["on"])
            if m["on"]: self.send({"type": "show_state", "st": self.st, "why": self.why})
    def stop(self): self.on = False; self.a.close()
class Share:                                 # the teacher's browser
    def __init__(self, ck, origin=None):
        self.ws = WS("127.0.0.1", HTTP, "/share", pin, headers=f"Cookie: {ck}\r\nOrigin: {origin or f'https://127.0.0.1:{HTTP}'}\r\n")
    def next(self, s=5):
        try: m = self.ws.recv(s)
        except (OSError, TimeoutError): return None
        return m and json.loads(m).get("type")
    def start(self, kind="all", target=""): self.ws.send(json.dumps({"type": "start", "kind": kind, "target": target})); return self.next()
    def pic(self, d): self.ws.send_bin(d); return self.next()
    def close(self): self.ws.close()
def snap(c=None): return call(c or adm, "/snapshot")[1]
def st(k=0): s = snap()["shares"]; return {i: p["st"] for i, p in s[k]["pcs"].items()} if len(s) > k else None
def audit(): return open(os.path.join(tmp, "audit.log"), encoding="utf8").read()
jpg = lambda n, size=2000: b"\xff\xd8" + n.to_bytes(4, "big") + bytes(size)
P, sh, sh2 = {}, None, None
try:
    adm = login(); pin, join = pin_from_args(None, tmp + "/server.crt"), join_key_from_args(None, tmp + "/agents.json")
    P["A"] = PC("A"); P["B"] = PC("B", slow=.4); P["OLD"] = PC("OLD", show=False); P["NO"] = PC("NO", st="fail", why="no desktop"); P["M"] = PC("M")
    until(lambda: len(snap()["machines"]) == 5)
    call(adm, "/maint", {"ids": ["M"], "on": True, "text": "x"})
    call(adm, "/users/add", {"name": "kru", "role": "teacher", "password": "password-1", "mine": "test-password"})
    call("", "/login", {"name": "kru", "password": "password-1"}); tea = call.head.get("Set-Cookie", "").split(";")[0]

    for what, ck, origin in (("without a login", "ci_session=x", None), ("from another site", adm, "https://evil.example")):
        x = Share(ck, origin); check(f"refused {what}", x.next() is None and x.ws.code == 4401, x.ws.code)
    x = Share(tea); x.ws.send_bin(jpg(0)); check("a picture before the start is ignored", x.next(1) is None and snap()["shares"] == [])
    x.start("group", "nope"); check("unknown group", x.ws.code == 4404, x.ws.code)

    sh = Share(tea); check("a teacher can start", sh.start() == "next")
    check("who sees it", until(lambda: st() == {"A": "on", "B": "on", "OLD": "old", "NO": "fail"}), st())
    s = snap()["shares"][0]; check("the reason, and by whom", s["pcs"]["NO"]["why"] == "no desktop" and s["by"] == "kru" and s["kind"] == "all", s)
    for n in range(1, 21): sh.pic(jpg(n)); time.sleep(.02)
    check("a fast computer gets them all, in order", until(lambda: P["A"].got == [jpg(n) for n in range(1, 21)], 3), len(P["A"].got))
    check("a slow one skips, and gets the last", until(lambda: P["B"].got[-1:] == [jpg(20)], 5) and len(P["B"].got) < 12, len(P["B"].got))
    check("nobody else gets any", not P["NO"].got and not P["OLD"].got and not P["M"].got and P["M"].said == [])
    big = jpg(21, 2500000); sh.pic(big); check("2.5 MB in one piece", until(lambda: P["A"].got[-1] == big), len(P["A"].got[-1]))
    n = len(P["A"].got); sh.ws.send_bin(b"GIF89a" + bytes(100)); sh.ws.send_bin(jpg(1, 3200000)); time.sleep(.5); check("only jpeg pictures up to 3 MB", len(P["A"].got) == n)
    sh.pic(jpg(22))

    P["C"] = PC("C"); check("one that comes later sees the last picture", until(lambda: P["C"].got == [jpg(22)]), (st(), len(P["C"].got)))
    call(adm, "/maint", {"ids": ["M"], "on": False}); check("so does one whose maintenance ends", until(lambda: P["M"].got == [jpg(22)]))
    call(adm, "/maint", {"ids": ["M"], "on": True}); check("maintenance takes it away", until(lambda: P["M"].said == [True, False] and "M" not in st()))
    P["C"].stop(); check("gone", until(lambda: st()["C"] == "off")); P["C"] = PC("C"); check("and back", until(lambda: P["C"].got == [jpg(22)]), st())

    P["A"].send({"type": "show_state", "st": "closed", "why": ""}); check("the teacher sees who closed it", until(lambda: st()["A"] == "closed"))
    n = len(P["A"].got); sh.pic(jpg(23)); time.sleep(1.5); check("it stays closed", len(P["A"].got) == n and st()["A"] == "closed")
    sh.ws.send(json.dumps({"type": "again"})); check("shown again", until(lambda: st()["A"] == "on" and P["A"].got[-1] == jpg(23)), st())

    sh2 = Share(adm); sh2.start("pc", "A"); check("a computer shows one screen at a time", until(lambda: st(1) == {"A": "busy"}), st(1))
    sh.close(); sh = None; check("the browser is closed: the windows go", until(lambda: P["B"].said[-1] is False and len(snap()["shares"]) == 1))
    check("the one that waited is next", until(lambda: st() == {"A": "on"}), st())
    call(adm, "/logout", {}); check("a logout ends it", until(lambda: P["A"].said[-1] is False, 5), P["A"].said)
    adm = login(); check("nothing left", snap()["shares"] == [])
    log = audit(); check("it is in the log", all(x in log for x in ("screen shown to all computers", "screen no longer shown to all computers", "screen on A: closed the window", "screen on NO: cannot show the teacher's screen: no desktop")), log[-600:])
finally:
    for p in P.values(): p.stop()
    for x in (sh, sh2):
        if x: x.close()
    srv.terminate(); srv.wait()
    if bad: print(open(os.path.join(tmp, "log"), errors="replace").read()[-1500:])
    shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bad > 0)
