#!/usr/bin/env python3
"""Tests updates: copies of build/server, build/agent and build/helper in a temporary folder. The
"new" programs are the same ones with a few bytes added, and scripts that fail in different ways.
Takes about 4 minutes: once the server is gone after the swap, and the old program comes back after 2 minutes.
macOS and Linux. Needs ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281). Only the Python standard library is used.
"""
import hashlib, http.client, json, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore, pin_from_args, join_key_from_args
bad_n = 0
def check(what, ok, more=""):
    global bad_n
    bad_n += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080))
for port in (PORT, PORT + 1):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-upd-"))
home, srvdir, agdir, fake = (os.path.join(tmp, x) for x in ("home", "srv", "agent", "bin"))
down = os.path.join(home, "Downloads" if sys.platform == "darwin" else "ดาวน์โหลด")
for d in (srvdir, agdir, fake, down, home + "/.config"): os.makedirs(d)
open(home + "/.config/user-dirs.dirs", "w").write('XDG_DOWNLOAD_DIR="$HOME/ดาวน์โหลด"\n')
for n in ("osascript", "notify-send"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "NOTICE $*" >> "{tmp}/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(PORT + 1)], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ag, hlp = serve(), None, None
def call(ck, path, body=None, raw=None, **h):
    c = http.client.HTTPSConnection("127.0.0.1", PORT + 1, context=TLS, timeout=30)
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
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def sha(p): return hashlib.sha256(open(p, "rb").read()).hexdigest()
def state(): return call(adm, "/updates")[1]
def pc(): return next((x for x in state()["pcs"] if x["id"] == "PC-1"), {})
def job(k="agent"): return pc().get(k + "_job", {})
def upload(data, mine="test-password"):
    r = call(adm, "/updates/new", {"size": len(data), "mine": mine})
    if r[0] != 200: return r
    f, at = r[1]["f"], 0
    while at < len(data):
        c = http.client.HTTPSConnection("127.0.0.1", PORT + 1, context=TLS, timeout=20)
        c.request("POST", "/updates/data", data[at:at + 4000000], {"Content-Type": "application/octet-stream", "X-File": f, "X-At": str(at), "Cookie": adm})
        a = c.getresponse(); j = json.loads(a.read()); r = (a.status, j); c.close()
        if a.status != 200: return r
        at = j["have"]
    return r
def left(d, n): return sorted(x for x in os.listdir(d) if x.startswith(n + "."))
def run(d, n, *more): return subprocess.Popen([os.path.join(d, n), "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "PC-1", *more], cwd=d, env={**os.environ, "HOME": home, "PATH": fake + ":" + os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, n + ".log"), "a"), stderr=subprocess.STDOUT)
up = lambda: socket.socket().connect_ex(("127.0.0.1", PORT + 1)) == 0
ag = hp = None
AG, HP = os.path.join(agdir, "agent"), os.path.join(tmp, "hp", "helper")
try:
    check("the server starts", until(up))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    ag = run(agdir, "agent", "--join-key", join)
    check("the agent says what it is", until(lambda: pc().get("agent", {}).get("sha") == sha(AG) and pc()["agent"]["why"] == "", 15), pc())
    osn, arch = pc()["agent"]["os"], pc()["agent"]["arch"]; mark = f"CI-BUILD|agent|{osn}|{arch}|END"
    old = open(AG, "rb").read(); new = old + b"\0new one"
    check("wrong password", upload(new, "nope")[0] == 403)
    check("not one of our programs", upload(b"hello" * 100)[1].get("error") == "not a program" and state()["builds"] == [])
    r = upload(new); check("upload", r[0] == 200 and r[1]["kind"] == "agent" and r[1]["os"] == osn and r[1]["arch"] == arch, r)
    b = state()["builds"]; check("it is there", len(b) == 1 and b[0]["sha"] == hashlib.sha256(new).hexdigest() and b[0]["size"] == len(new), b)
    call(adm, "/users/add", {"name": "it", "role": "staff", "password": "password-2", "mine": "test-password"}); it = login("password-2", "it")
    check("pieces of a program: administrators only", [call(c, "/updates/data", raw=b"x", X_File="0", X_At=0)[0] for c in ("", it, adm)] == [401, 403, 404])
    check("unknown ones", call(adm, "/update", {"id": "nobody"})[0] == 404 and call(adm, "/update", {"group": "g9"})[0] == 404 and call(adm, "/update", {})[0] == 400)
    r = call(adm, "/update", {"id": "PC-1"}); check("update", r == (200, {"ok": True, "n": 1}), r)
    check("done", until(lambda: job().get("st") == "done", 40), (job(), open(os.path.join(tmp, "agent.log")).read()[-600:]))
    check("the new program runs, as the same process", pc()["agent"]["sha"] == hashlib.sha256(new).hexdigest() == sha(AG) and ag.poll() is None)
    check("nothing is left behind", until(lambda: left(agdir, "agent") == ["agent.key"], 10), left(agdir, "agent"))
    check("nothing more to do", call(adm, "/update", {"all": True})[1].get("n") == 0)
    def bad(name, script, want, s):
        r = upload(script.encode()); check(name + ": upload", r[0] == 200, r)
        check(name + ": started", call(adm, "/update", {"all": True, "kind": "agent"})[1].get("n") == 1)
        check(name + ": told", until(lambda: job().get("st") == "failed", s) and want in job()["why"], job())
        check(name + ": the one before runs", until(lambda: pc().get("agent", {}).get("sha") == hashlib.sha256(new).hexdigest(), 10) and sha(AG) == hashlib.sha256(new).hexdigest())
        check(name + ": nothing is left behind", until(lambda: left(agdir, "agent") == ["agent.key"], 10), left(agdir, "agent"))
    bad("does not start", f"#!/bin/sh\n# {mark}\nexit 1\n", "does not start", 30)
    bad("ends at once", f"#!/bin/sh\n# {mark}\n[ \"$1\" = --build-info ] && exit 0\nexit 1\n", "ended by itself", 60)
    # that one took over the process and ended; the one before is now a child of nobody
    ag.wait(10); ag = None
    pids = subprocess.run(["pgrep", "-f", AG], capture_output=True, text=True).stdout.split(); check("exactly one agent", len(pids) == 1, pids)
    # a good program, but the server is gone right after the swap: nothing to sign in to
    slow = old + b"\0slow"; want = hashlib.sha256(slow).hexdigest(); upload(slow); call(adm, "/update", {"all": True, "kind": "agent"})
    check("cannot sign in: swapped", until(lambda: os.path.exists(AG) and sha(AG) == want, 30)); srv.kill(); srv.wait()
    time.sleep(60); check("cannot sign in: tries for a while", sha(AG) == want)
    check("cannot sign in: the one before is back", until(lambda: os.path.exists(AG) and sha(AG) == hashlib.sha256(new).hexdigest(), 150), left(agdir, "agent"))
    srv = serve(); check("the server again", until(up)); adm = login("test-password", "admin")
    check("cannot sign in: it connects", until(lambda: pc().get("agent", {}).get("sha") == hashlib.sha256(new).hexdigest(), 40), pc())
    check("cannot sign in: nothing is left behind", until(lambda: left(agdir, "agent") == ["agent.key"], 10), left(agdir, "agent"))
    pids = subprocess.run(["pgrep", "-f", AG], capture_output=True, text=True).stdout.split(); check("still exactly one agent", len(pids) == 1, pids)
    # the helper, and the agent beside it in a folder that the agent may not change
    os.makedirs(os.path.dirname(HP)); shutil.copy(os.path.join(BUILD, "helper"), HP)
    with open(os.path.join(tmp, "hp", "helper.join"), "w") as f: f.write(join + "\n")
    hp = run(os.path.join(tmp, "hp"), "helper", "--foreground")
    check("the helper says what it is", until(lambda: pc().get("helper", {}).get("sha") == sha(HP), 15), pc())
    hnew = open(HP, "rb").read() + b"\0new one"; r = upload(hnew); check("upload for the helper", r[0] == 200 and r[1]["kind"] == "helper", r)
    r = call(adm, "/update", {"id": "PC-1", "kind": "helper"}); check("the helper is updated", r[1].get("n") == 1 and until(lambda: job("helper").get("st") == "done", 40), (r, job("helper")))
    check("and nothing is left behind", until(lambda: left(os.path.join(tmp, "hp"), "helper") == ["helper.key"], 10), left(os.path.join(tmp, "hp"), "helper"))
    for p in pids: 
        try: os.kill(int(p), signal.SIGINT)
        except ProcessLookupError: pass
    for p in subprocess.run(["pgrep", "-f", AG], capture_output=True, text=True).stdout.split(): os.kill(int(p), signal.SIGINT)
    until(lambda: not subprocess.run(["pgrep", "-f", AG], capture_output=True).stdout, 10)
    side = os.path.join(tmp, "hp", "agent"); shutil.copy(AG, side); key = os.path.join(home, "agent.key"); shutil.copy(os.path.join(agdir, "agent.key"), key)
    hp.send_signal(signal.SIGINT); hp.wait(10); hp = run(os.path.join(tmp, "hp"), "helper", "--foreground")
    # ro: the same file through a folder that cannot be written. a bind mount would need root, so the agent is
    # only told to say so, by running it from a folder without the right to write
    ro = os.path.join(tmp, "ro"); os.mkdir(ro); shutil.copy(AG, os.path.join(ro, "agent")); os.chmod(ro, 0o555)
    ag = run(ro, "agent", "--key-file", key)
    check("an agent without the right to change itself says so", until(lambda: "no right" in pc().get("agent", {}).get("why", "") and pc().get("helper", {}).get("side") == sha(side), 20), pc())
    new2 = old + b"\0newer"; upload(new2); call(adm, "/update", {"id": "PC-1", "kind": "agent"})
    check("the helper does it", until(lambda: sha(side) == hashlib.sha256(new2).hexdigest(), 30), job())
    check("and the agent starts again", until(lambda: job().get("st") == "failed" and "old program" in job()["why"], 30), job())   # this one is in another folder, so it is still the old one
    check("removed from the server", call(adm, "/updates/delete", {"kind": "agent", "os": osn, "arch": arch})[0] == 200 and [x["kind"] for x in state()["builds"]] == ["helper"])
    srv.send_signal(signal.SIGINT); srv.wait(10); srv = serve(); check("after a new start of the server", until(up)); adm = login("test-password", "admin")
    check("the programs are still there", [(x["kind"], x["sha"]) for x in state()["builds"]] == [("helper", hashlib.sha256(hnew).hexdigest())], state()["builds"])
    check("audit log", all(x in audit() for x in ("update uploaded: agent for", "update of PC-1 started (1 program)", "update of the agent on PC-1 done", "update of the agent on PC-1 failed: ", "update upload refused (wrong password)", "update removed: agent")))
finally:
    for p in (ag, hp):
        if p and p.poll() is None: p.terminate(); p.wait(10)
    for p in subprocess.run(["pgrep", "-f", tmp + "/"], capture_output=True, text=True).stdout.split():
        if int(p) not in (os.getpid(), srv.pid): os.kill(int(p), signal.SIGTERM)
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    if os.path.isdir(os.path.join(tmp, "ro")): os.chmod(os.path.join(tmp, "ro"), 0o755)
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad_n} wrong" if bad_n else "all good"); sys.exit(bool(bad_n))
