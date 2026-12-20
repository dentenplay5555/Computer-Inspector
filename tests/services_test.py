#!/usr/bin/env python3
"""Tests managing services: a copy of build/server and the real build/helper, which runs as whoever
starts this and so only sees that user's own services. It makes one service of its own, works with
that one only and removes it again. macOS and Linux (systemd). Needs ports 8080 and 8081 free.
Only the Python standard library is used.
"""
import hashlib, http.client, json, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore, pin_from_args, join_key_from_args
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
if os.geteuid() == 0: sys.exit("not as root: this would be about the real services of this computer")
for port in (8080, 8081):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-serv-"))
home, srvdir, agdir, fake = (os.path.join(tmp, x) for x in ("home", "srv", "agent", "bin"))
down = os.path.join(home, "Downloads" if sys.platform == "darwin" else "ดาวน์โหลด")
for d in (srvdir, agdir, fake, down, home + "/.config"): os.makedirs(d)
open(home + "/.config/user-dirs.dirs", "w").write('XDG_DOWNLOAD_DIR="$HOME/ดาวน์โหลด"\n')
for n in ("osascript", "notify-send"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "NOTICE $*" >> "{tmp}/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ag, hlp = serve(), None, None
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
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def starth():
    open(tmp + "/helper.join", "w").write(join)
    return subprocess.Popen([os.path.join(BUILD, "helper"), "--pin", pin, "--id", "PC-1", "--key-file", tmp + "/helper.key", "--join-file", tmp + "/helper.join"], env={**os.environ, "HOME": home}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "hlog"), "a"), stderr=subprocess.STDOUT)
def machine(): return next((x for x in call(adm, "/snapshot")[1]["machines"] if x["id"] == "PC-1"), {})
def all_(): r = call(adm, "/services", {"id": "PC-1"}); return r[1].get("list", []) if r[0] == 200 else r
def it(): return next((x for x in all_() if x["id"] == me_), {})
def do(what, name=None): r = call(adm, "/service", {"id": "PC-1", "service": name or me_, "what": what}); return "" if r[0] == 200 else (r[1] or {}).get("why") or r[0]
def ctl(*a): return subprocess.run(a, capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"})
mac = sys.platform == "darwin"
me_ = f"ci-test-{os.getpid()}"; mark = tmp + "/mark"
runs = lambda: int(open(mark).read().count("x")) if os.path.exists(mark) else 0
if mac:
    unit = f"{home}/Library/LaunchAgents/{me_}.plist"; os.makedirs(os.path.dirname(unit))
    open(unit, "w").write(f'''<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>Label</key><string>{me_}</string><key>ProgramArguments</key><array><string>/bin/sh</string><string>-c</string><string>echo x &gt;&gt; {mark}; exec sleep 600</string></array><key>RunAtLoad</key><true/></dict></plist>''')
else:
    unit = f"/run/user/{os.getuid()}/systemd/user/{me_}.service"     # gone after a restart whatever happens
    if not os.path.isdir(f"/run/user/{os.getuid()}/systemd"): sys.exit("needs a systemd user session")
    os.makedirs(os.path.dirname(unit), exist_ok=True)
    open(unit, "w").write(f"[Unit]\nDescription=Made by a test\n[Service]\nExecStart=/bin/sh -c 'echo x >> {mark}; exec sleep 600'\n[Install]\nWantedBy=default.target\n")
    ctl("systemctl", "--user", "daemon-reload")
try:
    check("the server starts", until(lambda: socket.socket().connect_ex(("127.0.0.1", 8081)) == 0))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    check("account it", call(adm, "/users/add", {"name": "it", "role": "staff", "password": "test-password-2", "mine": "test-password"})[0] == 200); staff = login("test-password-2", "it")
    ag = subprocess.Popen([os.path.join(agdir, "agent"), "--host", "127.0.0.1", "--pin", pin, "--id", "PC-1", "--join-key", join], cwd=agdir, env={**os.environ, "HOME": home, "PATH": fake + ":" + os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    check("without a helper there are none", until(lambda: machine().get("svc") is False, 15) and call(adm, "/services", {"id": "PC-1"})[0] == 409)
    hlp = starth(); check("the helper offers it", until(lambda: machine().get("svc") is True, 15), open(tmp + "/hlog").read())
    check("only administrators", call(staff, "/services", {"id": "PC-1"})[0] == 403 and call(staff, "/service", {"id": "PC-1", "service": me_, "what": "start"})[0] == 403)
    x = it(); check("the list", x.get("state") == "off" and x.get("start") == ("auto" if mac else "manual"), x or all_())
    if not mac: check("its name", x.get("name") == "Made by a test", x)
    r = do("start"); check("start", r == "" and until(lambda: runs() == 1) and it().get("state") == "on", (r, it()))
    r = do("start"); check("start again changes nothing", r == "" and runs() == 1, r)
    r = do("restart"); check("restart", r == "" and until(lambda: runs() == 2) and it().get("state") == "on", (r, runs()))
    r = do("stop"); check("stop", r == "" and it().get("state") == "off", (r, it()))
    r = do("restart"); check("restart one that is stopped", r == "" and until(lambda: runs() == 3), r); do("stop")
    r = do("off"); check("switched off", r == "" and it().get("start") == "off", (r, it()))
    if not mac: r = do("start"); check("then it does not start", r == "it is switched off", r)
    r = do("auto"); check("starts by itself", r == "" and it().get("start") == "auto", (r, it()))
    r = do("manual"); check("when needed", r == ("macOS has no such setting" if mac else "") and (mac or it().get("start") == "manual"), r)
    for n in ("ci-no-such", "--version", "../x", "a b", "x\n"): r = do("stop", n); check(f"unknown: {n!r}", r == "unknown service", r)
    check("only known actions", call(adm, "/service", {"id": "PC-1", "service": me_, "what": "kill"})[0] == 400)
    # its own service; here there is none of that name, so nothing could happen even without the check
    r = do("stop", "computer-inspector-helper"); check("not the helper itself", r == "it has to keep running", r)
    log = audit(); check("audit log", all(f'service "{me_}" on PC-1 {w}' in log for w in ("started", "stopped", "restarted", "switched off", "set to start by itself")) and "did not work: unknown service" in log, log[-900:])
finally:
    for p in (ag, hlp):
        if p and p.poll() is None: p.terminate(); p.wait(10)
    if mac:
        ctl("/bin/launchctl", "enable", f"gui/{os.getuid()}/{me_}"); ctl("/bin/launchctl", "bootout", f"gui/{os.getuid()}/{me_}")
    else:
        ctl("systemctl", "--user", "unmask", me_); ctl("systemctl", "--user", "disable", "--now", me_)
        if os.path.exists(unit): os.remove(unit)
        ctl("systemctl", "--user", "daemon-reload"); ctl("systemctl", "--user", "reset-failed", me_)
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
