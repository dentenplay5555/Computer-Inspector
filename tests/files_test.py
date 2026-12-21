#!/usr/bin/env python3
"""Tests sending files: a copy of build/server and the real build/agent with a made-up home folder,
plus pretend agents. Notices go to a stand-in, not to the desktop. macOS and Linux.
Needs ports 8080 and 8081 free. Only the Python standard library is used.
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
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-files-"))
home, srvdir, agdir, fake = (os.path.join(tmp, x) for x in ("home", "srv", "agent", "bin"))
down = os.path.join(home, "Downloads" if sys.platform == "darwin" else "ดาวน์โหลด")
for d in (srvdir, agdir, fake, down, home + "/.config"): os.makedirs(d)
open(home + "/.config/user-dirs.dirs", "w").write('XDG_DOWNLOAD_DIR="$HOME/ดาวน์โหลด"\n')
for n in ("osascript", "notify-send"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "NOTICE $*" >> "{tmp}/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
shared = os.path.join(srvdir, "shared-files"); os.mkdir(shared)
open(f"{shared}/{'0' * 16}", "w").write("old"); open(f"{shared}/mine.txt", "w").write("not ours")
def serve(): return subprocess.Popen([exe], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ag = serve(), None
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
def info(f): return next((x for x in call(adm, "/files")[1]["files"] if x["f"] == f), {})
def got(name): return open(os.path.join(down, name), "rb").read() if os.path.exists(os.path.join(down, name)) else None
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def start(*more):
    return subprocess.Popen([os.path.join(agdir, "agent"), "--host", "127.0.0.1", "--pin", pin, "--id", "PC-1", "--join-key", join, *more], cwd=agdir,
        env={**{k: v for k, v in os.environ.items() if not k.startswith("XDG_")}, "HOME": home, "PATH": fake + ":" + os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
up = lambda: socket.socket().connect_ex(("127.0.0.1", 8081)) == 0
try:
    until(lambda: os.path.exists(os.path.join(srvdir, "agents.json")) and up())
    pin, join = pin_from_args(None, os.path.join(srvdir, "server.crt")), join_key_from_args(None, os.path.join(srvdir, "agents.json"))
    adm = login("test-password", "admin")
    for n in ("ann", "bob"): call(adm, "/users/add", {"name": n, "role": "teacher", "password": "password-1", "mine": "test-password"})
    ann, bob = login("password-1", "ann"), login("password-1", "bob")
    check("left-over files are cleaned up, others are left alone", os.listdir(shared) == ["mine.txt"], os.listdir(shared))
    ag = start(); check("the agent joins", until(lambda: any(m["id"] == "PC-1" for m in call(adm, "/snapshot")[1]["machines"]), 15))

    f = send("แบบฝึกหัด 1.pdf", b"hello", ck=ann); check("a small file arrives, sent by a teacher", until(lambda: got("แบบฝึกหัด 1.pdf") == b"hello"), f)
    check("told: 1 of 1 has it", until(lambda: info(f).get("over")) and info(f)["done"] == 1, info(f))
    f = send("แบบฝึกหัด 1.pdf", b"second"); check("the same name again: both are there", until(lambda: got("แบบฝึกหัด 1 (2).pdf") == b"second") and got("แบบฝึกหัด 1.pdf") == b"hello")
    f = send("empty.txt", b""); check("an empty file", until(lambda: got("empty.txt") == b""))
    big = os.urandom(1 << 20) * 60; t = time.time(); f = send("big.bin", big); t1 = time.time()
    check("60 MB", until(lambda: info(f).get("over"), 60) and got("big.bin") == big); print(f"      upload {60 / (t1 - t):.0f} MB/s, to the computer {60 / max(.01, time.time() - t1):.0f} MB/s")
    check("nothing stays on the server", until(lambda: os.listdir(shared) == ["mine.txt"]), os.listdir(shared))
    for name, want in (("../../evil.txt", "evil.txt"), ("a\\b\\c.txt", "c.txt"), (".bashrc", "bashrc"), ("NUL.txt", "_NUL.txt"), ("x\u202Efdp.exe", "xfdp.exe"), ("q?:*.txt", "q___.txt"), ("ยาว" * 100 + ".docx", None)):
        f = send(name, b"n"); until(lambda: info(f).get("over"))
        check(f"name {name[:14]!r}", (want is None and any(x.endswith(".docx") and len(x.encode()) <= 180 for x in os.listdir(down))) or (want and got(want) == b"n"), os.listdir(down))
    seen = {os.path.relpath(os.path.join(d, x), home) for d, _, fs in os.walk(home) for x in fs if not d.startswith(down)}
    # the system's programs keep files of their own there (flatpak, the list of the user's folders)
    seen = {x for x in seen if not x.startswith((".config/", ".local/share/flatpak/", ".cache/", "Library/")) or os.path.basename(x) in ("evil.txt", "c.txt", "bashrc", "xfdp.exe")}
    check("nothing outside the folder", sorted(os.listdir(tmp)) == sorted(set(os.listdir(tmp)) - {"evil.txt"}) and not seen, sorted(seen))
    os.symlink(f"{tmp}/outside", f"{down}/link.txt"); f = send("link.txt", b"n"); until(lambda: info(f).get("over"))
    check("a link with that name is not followed", not os.path.exists(f"{tmp}/outside") and got("link (2).txt") == b"n")
    time.sleep(4); n0 = open(f"{tmp}/notices").read().count("NOTICE"); fs = [send(f"many{i}.txt", b"x") for i in range(5)]; time.sleep(6)
    nt = open(f"{tmp}/notices").read(); check("five files, one notice", nt.count("NOTICE") == n0 + 1 and "5 files" in nt, nt[-300:])

    # broken connections and a computer that was away
    ag.send_signal(signal.SIGSTOP); f = send("pause.bin", big); ag.send_signal(signal.SIGCONT); until(lambda: info(f).get("got", 0) > 0, 5); ag.terminate(); ag.wait()
    check("the agent ends in between: nothing half is left", not [x for x in os.listdir(down) if x.endswith(".part")], os.listdir(down))
    f2 = send("later.txt", b"later"); check("away: it waits", info(f2)["done"] == 0 and not info(f2)["over"])
    open(f"{down}/ci-{'a' * 16}.part", "w").write("x"); ag = start()
    check("back: it gets both", until(lambda: got("later.txt") == b"later" and got("pause.bin") == big, 60), info(f))
    check("a half file from a crash is cleaned up", not [x for x in os.listdir(down) if x.endswith(".part")])
    store = KeyStore(os.path.join(tmp, "keys.json"), pin)
    def pretend(i, files=True):
        a = Agent("127.0.0.1", 8080, pin, i, store, join).connect(); a.ws.binary = True
        a.send({"type": "head", "cpu_model": "x", "core": 4, "ram_tot_mb": 8000, **({"files": True} if files else {})})
        a.send({"type": "metrics", "id": i, "cpu": 1, "ram": 1, "disk": 1, "rx": 1, "tx": 1, "os": "linux", "ts": 1}); return a
    def wait(a, f=None, s=5):
        end = time.time() + s
        while time.time() < end:
            m = a.ws.recv(.3)
            if isinstance(m, bytes): return m
            if m and json.loads(m).get("type") == "files" and (f is None or any(x["f"] == f for x in json.loads(m)["list"])): return json.loads(m)["list"]
    p2, old = pretend("PC-2"), pretend("PC-3", False); time.sleep(.5)
    f = send("one.bin", b"0123456789" * 60000, id="PC-2"); o = wait(p2, f)
    check("only its own files are offered", [x["f"] for x in o] == [f] and o[0]["sha"] == hashlib.sha256(b"0123456789" * 60000).hexdigest(), o)
    p2.ws.send(json.dumps({"type": "file_get", "f": f, "at": 600000 - 5})); m = wait(p2); check("a piece from any place", m[:17] == b"F" + f.encode() and struct.unpack(">Q", m[17:25])[0] == 599995 and m[25:] == b"56789", m)
    g = send("other.txt", b"secret", id="PC-1"); p2.ws.send(json.dumps({"type": "file_get", "f": g, "at": 0})); p2.ws.send(json.dumps({"type": "file_get", "f": f, "at": 10 ** 9}))
    check("not another computer's file, nothing past the end", not isinstance(wait(p2, "-", 1.5), bytes))
    p2.ws.send(json.dumps({"type": "file_done", "f": f, "ok": False, "why": "the disk is full"})); check("a failure is told", until(lambda: info(f).get("bad") == [{"id": "PC-2", "why": "the disk is full"}]) and info(f)["over"], info(f))
    f = send("old.txt", b"x", id="PC-3"); check("an older agent: said so", until(lambda: "too old" in str(info(f).get("bad"))), info(f))
    f = send("all.txt", b"all", all=True); p2.ws.send(json.dumps({"type": "file_done", "f": f, "ok": True}))
    check("to all computers", until(lambda: info(f).get("over")) and (info(f)["done"], info(f)["all"]) == (2, 3) and got("all.txt") == b"all", info(f))
    f = send("stop.txt", b"x", ck=ann, id="PC-2"); check("another teacher cannot cancel it", call(bob, "/file/cancel", {"f": f})[0] == 404 and not info(f)["over"])
    wait(p2, f); check("cancelled by its teacher", call(ann, "/file/cancel", {"f": f})[0] == 200 and wait(p2) == [] and info(f)["off"])

    # wrong requests
    s, j = call(ann, "/file", {"name": "u.txt", "size": 10, "id": "PC-2"}); f = j["f"]
    d = lambda raw, at=0, ck=ann, f=f: call(ck, "/file/data", raw=raw, X_File=f, X_At=at)
    check("somebody else's upload", d(b"x", ck=bob)[0] == 404)
    check("too much", d(b"x" * 11)[0] == 400); check("in the wrong place", d(b"x", 5) == (409, {"error": "at", "have": 0}))
    check("the same piece twice", d(b"12345")[0] == 200 and d(b"12345") == (409, {"error": "at", "have": 5}))
    check("not offered before all of it is there", info(f)["ready"] is False and not wait(p2, f, 1))
    check("bad places", d(b"x", "-1")[0] == 400 and d(b"x", "9" * 30)[0] == 400 and d(b"x", f="../../x")[0] == 404)
    check("a piece that is too large", d(b"x" * (4 * 1024 * 1024 + 1))[0] == 413)
    check("only as bytes, not as a form", call(ann, "/file/data", raw=b"x", Content_Type="text/plain", X_File=f, X_At=5)[0] == 415)
    check("without a login", call("", "/file", {"name": "x", "size": 1, "all": True})[0] == 401 and d(b"x", 5, ck="")[0] == 401 and call("", "/files")[0] == 401)
    for b in ({"name": "x", "size": -1, "id": "PC-1"}, {"name": "x", "size": 3 << 30, "id": "PC-1"}, {"name": "..", "size": 1, "id": "PC-1"}, {"name": "x", "size": 1}):
        check("refused", call(ann, "/file", b)[0] == 400, b)
    check("unknown computer and group", call(ann, "/file", {"name": "x", "size": 1, "id": "NO"})[0] == 404 and call(ann, "/file", {"name": "x", "size": 1, "group": "g9"})[0] == 404)
    ag.terminate(); ag.wait(); ag = start("--no-control"); f = send("no.txt", b"x"); check("--no-control refuses", until(lambda: "no-control" in str(info(f).get("bad")), 15) and got("no.txt") is None, info(f))
    a = audit(); check("in the log", 'ann (127.0.0.1)  file "แบบฝึกหัด 1.pdf" (5 bytes) to PC-1' in a and 'file "all.txt" to all computers: 2 of 3 have it; PC-3: the agent is too old' in a, a[-600:])
    ag.terminate(); ag.wait(); p2.close(); srv.send_signal(signal.SIGINT); srv.wait(); check("the server leaves nothing behind", os.listdir(shared) == ["mine.txt"], os.listdir(shared))
finally:
    for p in (ag, srv):
        if p and p.poll() is None: p.send_signal(signal.SIGCONT); p.terminate(); p.wait()
    if os.environ.get("KEEP"): print(tmp)
    else: shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bool(bad))
