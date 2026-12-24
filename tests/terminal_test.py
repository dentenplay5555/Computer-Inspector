#!/usr/bin/env python3
"""Tests the remote terminal: a copy of build/server and the real build/helper, which runs as the
person who starts the test, so the only account is theirs. macOS and Linux.
Needs ports 8080 and 8081 free. Only the Python standard library is used.
"""
import http.client, json, os, pwd, shutil, signal, socket, subprocess, sys, tempfile, time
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
tmp = tempfile.mkdtemp(prefix="ci-term-")
exe = os.path.join(tmp, "server"); shutil.copy(os.path.join(BUILD, "server"), exe)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(tmp, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
srv = subprocess.Popen([exe], cwd=tmp, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
hlp = None
ME = pwd.getpwuid(os.getuid()).pw_name
def call(ck, path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", 8081, context=TLS, timeout=15)
    c.request("POST" if body is not None else "GET", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, None
def login(pw, name):
    call("", "/login", {"password": pw, "name": name}); return call.head.get("Set-Cookie", "").split(";")[0]
def audit(): return open(os.path.join(tmp, "audit.log"), encoding="utf8").read()
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.2)
    return False
def machine(): return next((m for m in call(adm, "/snapshot")[1]["machines"] if m["id"] == "PC-1"), {})

class Term:
    def __init__(self, ck, pc="PC-1", origin="https://127.0.0.1:8081"):
        self.ws = WS("127.0.0.1", 8081, f"/terminal?id={pc}", pin, headers=f"Cookie: {ck}\r\nOrigin: {origin}\r\n")
        self.ws.binary = True; self.out = b""; self.msgs = []; self.acks = True
    def step(self, t=.3):
        try: m = self.ws.recv(t)
        except (ConnectionError, OSError): return False
        if isinstance(m, bytes):
            self.out += m
            if self.acks: self.say(type="ack", n=len(m))
        elif m: self.msgs.append(json.loads(m))
        return True
    def say(self, **o): self.ws.send(json.dumps(o))
    def got(self, f, s=10):
        end = time.time() + s
        while time.time() < end:
            if f(): return True
            if not self.step(): return bool(f())
        return False
    def msg(self, kind): return next((m for m in self.msgs if m["type"] == kind), None)
    def closed(self, s=5):
        end = time.time() + s
        while time.time() < end and self.step(): pass
        return self.ws.code
    def open(self):
        self.got(lambda: self.msg("accounts"))
        self.say(type="open", account=ME, cols=100, rows=30)
        return self.got(lambda: self.msg("on"))
    def run(self, cmd, want, s=10):
        self.ws.send_bin(cmd.encode() + b"\r"); return self.got(lambda: want in self.out, s)
try:
    until(lambda: os.path.exists(os.path.join(tmp, "server.crt")) and os.path.exists(os.path.join(tmp, "agents.json"))); time.sleep(1)
    pin, join = pin_from_args(None, os.path.join(tmp, "server.crt")), join_key_from_args(None, os.path.join(tmp, "agents.json"))
    adm = login("test-password", "admin")
    store = KeyStore(os.path.join(tmp, "keys.json"), pin)
    pc = Agent("127.0.0.1", 8080, pin, "PC-1", store, join).connect()
    def metrics(): pc.send({"type": "metrics", "id": "PC-1", "cpu": 1, "ram": 1, "disk": 1, "rx": 1, "tx": 1, "os": "linux", "ts": int(time.time() * 1000)})
    pc.send({"type": "head", "cpu_model": "x", "core": 4, "ram_tot_mb": 8000}); metrics()
    check("the computer shows, without a helper", until(lambda: machine().get("helper") is False), machine())
    check("no helper: no terminal", Term(adm).closed() == 4410)

    # the helper joins once, then signs in with its own key
    kf, jf = os.path.join(tmp, "h.key"), os.path.join(tmp, "h.join")
    def start(*more):
        return subprocess.Popen([os.path.join(BUILD, "helper"), "--pin", pin, "--id", "PC-1", "--key-file", kf, "--join-file", jf, *more],
                                stdout=open(os.path.join(tmp, "hlog"), "a"), stderr=subprocess.STDOUT)
    check("without a join key it ends and says so", start().wait(10) == 2)
    open(jf, "w").write("WRONG-KEY\n"); check("a wrong join key is refused", start().wait(10) == 3)
    open(jf, "w").write(join + "\n"); hlp = start()
    check("the helper joins", until(lambda: (metrics(), machine().get("helper") is True)[1]), open(os.path.join(tmp, "hlog")).read())
    check("the join key file is gone, the key file is private", not os.path.exists(jf) and os.stat(kf).st_mode & 0o77 == 0)
    check("its key is another one than the agent's", json.load(open(kf))["key"] != store.get("PC-1"))
    hlp.terminate(); hlp.wait(10); check("gone when it stops", until(lambda: machine().get("helper") is False))
    hlp = start(); check("signs in again with its key", until(lambda: machine().get("helper") is True))
    from ciproto import sign
    w = WS("127.0.0.1", 8080, "/agent", pin); n = json.loads(w.recv(5))["nonce"]
    w.send(json.dumps({"type": "auth", "role": "helper", "id": "PC-1", "sig": sign(store.get("PC-1"), f"ci-auth|{n}|PC-1#helper")}))
    check("the agent's key does not open the helper's place", json.loads(w.recv(5)).get("type") == "denied"); w.close()

    # who may
    for n, r in (("kru", "teacher"), ("it", "staff")): call(adm, "/users/add", {"name": n, "role": r, "password": "password-" + n, "mine": "test-password"})
    check("a teacher may not", Term(login("password-kru", "kru")).closed() == 4403)
    check("IT staff may not", Term(login("password-it", "it")).closed() == 4403)
    check("nobody without a login", Term("").closed() == 4401)
    check("no other site's page", Term(adm, origin="https://evil.example").closed() == 4401)
    check("an unknown computer", Term(adm, "PC-9").closed() == 4404)

    # a terminal
    t = Term(adm); t.got(lambda: t.msg("accounts"))
    check("only the own account without full rights", [a["name"] for a in t.msg("accounts")["list"]] == [ME], t.msg("accounts"))
    t.ws.send_bin(b"echo early\r"); t.step(.5); check("nothing can be typed before it is open", not t.out)
    check("opens", t.open())
    check("runs a command", t.run("echo $((6*7))x", b"42x"))
    check("is a real terminal with the right size", t.run("stty size", b"30 100"))
    t.say(type="size", cols=77, rows=22); time.sleep(.3)
    check("the size can change", t.run("stty size", b"22 77"))
    check("the shell has none of the helper's connections", t.run("echo n''=$(ls /dev/fd | wc -l)=", b"n=") and t.got(lambda: t.out.rsplit(b"n=", 1)[1].count(b"=")) and int(t.out.rsplit(b"n=", 1)[1].split(b"=")[0]) <= 8, t.out[-80:])
    t.ws.send_bin(b"sleep 60\r"); time.sleep(.5); t.ws.send_bin(b"\x03")
    check("ctrl+c stops a program", t.run("echo af''ter", b"after", 5))
    t.out = b""; check("much output arrives whole", t.run("seq 1 60000; echo do''ne", b"done", 40) and b"\n59999\r" in t.out and t.out.count(b"\n") >= 60000, len(t.out))
    # a browser that stops showing does not fill the memory, and ctrl+c still gets through
    t.acks = False; t.out = b""; t.ws.send_bin(b"yes\r"); end = time.time() + 3
    while time.time() < end: t.step(.2)
    check("waits for a slow browser", 0 < len(t.out) <= 300000, len(t.out))
    t.ws.send_bin(b"\x03"); t.say(type="ack", n=len(t.out)); t.acks = True
    check("goes on after it", t.run("echo ag''ain", b"again", 20))
    t.ws.send_bin(b"exit\r"); t.got(lambda: t.msg("end"))
    check("ends with the shell", t.msg("end") is not None and t.msg("end")["why"] == "", t.msgs)
    t = Term(adm); t.got(lambda: t.msg("accounts")); t.say(type="open", account="nobody-here", cols=80, rows=24)
    check("an unknown account is refused", t.got(lambda: t.msg("end")) and t.msg("end")["why"] == "unknown account", t.msgs)

    # ends when it should
    t = Term(adm); t.open(); mark = f"ci-mark-{os.getpid()}"
    t.run(f"sh -c 'echo up; sleep 300; : {mark}'", b"up\r")
    alive = lambda: subprocess.run(["pgrep", "-f", mark], capture_output=True).returncode == 0
    check("(a program runs in it)", until(alive, 3)); s = t.msg("on")["s"]; t.ws.close(); time.sleep(1)
    check("closing the window leaves it running, ending it does not", alive() and call(adm, "/terminals/end", {"id": "PC-1", "s": s})[0] == 200 and until(lambda: not alive()))
    two = login("test-password", "admin"); t = Term(two); t.open(); call(two, "/logout", {})
    check("logging out ends it", t.closed() == 4401, t.ws.code)
    many = [Term(adm) for _ in range(9)]; codes = [x.got(lambda: x.msg("accounts"), 3) for x in many]
    check("at most eight on one computer", codes == [True] * 8 + [False] and many[8].ws.code == 4429, codes)
    cpu = lambda: sum(float(x) * 60 ** i for i, x in enumerate(reversed(subprocess.run(["ps", "-o", "time=", "-p", str(srv.pid)], capture_output=True, text=True).stdout.strip().split(":"))))
    for x in many: x.ws.close()                  # gone without a goodbye, as after a crash
    time.sleep(1); t = Term(adm); check("browsers that vanish are noticed", t.got(lambda: t.msg("accounts"), 3), t.ws.code); t.ws.close()
    c = cpu(); time.sleep(4); check("and cost nothing", cpu() - c < 2, cpu() - c)
    t = Term(adm); t.open(); call(adm, "/revoke", {"id": "PC-1"})
    check("revoking the key ends it and locks the helper out", t.closed() == 4410 and until(lambda: hlp.poll() == 3, 15), (t.ws.code, hlp.poll()))
    a = audit()
    check("the log says who, where and as whom", f"admin (127.0.0.1)  terminal start PC-1 as {ME}" in a and f"terminal stop PC-1 as {ME}" in a and "kru (127.0.0.1)  not allowed: terminal" in a)
    check("the log has nothing that was typed", "echo" not in a and "stty" not in a)
    e = call(adm, "/timeline?cat=term")[1]; e = e.get("entries") or e.get("list") or e
    check("the timeline has its own kind for it", "terminal start PC-1" in json.dumps(e))
    check("a teacher's timeline leaves it out", "terminal" not in json.dumps(call(login("password-kru", "kru"), "/timeline")[1]))
finally:
    for p in (hlp, srv):
        if p and p.poll() is None: p.terminate(); p.wait()
print("\nall good" if not bad else f"\n{bad} wrong"); 
if not bad: shutil.rmtree(tmp)
else: print(tmp)
sys.exit(bad > 0)
