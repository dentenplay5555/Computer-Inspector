#!/usr/bin/env python3
"""Tests starting and quitting programs: a copy of build/server and the real build/agent, with a
made-up home folder that has three small test programs in it. Nothing else is started or closed.
macOS and Linux (needs gio there). Needs ports 8080 and 8081 free. Only the standard library is used.
"""
import http.client, json, os, shutil, socket, stat, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, pin_from_args, join_key_from_args
MAC = sys.platform == "darwin"
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
# it asks to quit the program "agent", which would close every other one of this user too
if subprocess.run(["pgrep", "-x", "agent"], capture_output=True).returncode == 0: sys.exit("an agent is running on this computer: stop it first, this test would close it")
for port in (8080, 8081):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-prog-"))
home = os.path.join(tmp, "home"); tag = f"citest{os.getpid()}"
src = os.path.join(tmp, "t.c")
open(src, "w").write('#include <fcntl.h>\n#include <signal.h>\n#include <unistd.h>\nint main(void){if(STUB)signal(SIGTERM,SIG_IGN);close(open(UP,O_CREAT|O_WRONLY,0600));for(int i=0;i<120;i++)sleep(1);return 0;}\n')
def make(name, stub):
    """a program in the made-up home folder; returns its key"""
    if MAC:
        app = f"{home}/Applications/{name}.app"; os.makedirs(app + "/Contents/MacOS"); exe = f"{app}/Contents/MacOS/{name}"
        open(app + "/Contents/Info.plist", "w").write(f'<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>{name}</string>'
            f'<key>CFBundleIdentifier</key><string>test.{name}</string><key>CFBundlePackageType</key><string>APPL</string><key>LSBackgroundOnly</key><true/></dict></plist>')
        key = app
    else:
        d = f"{home}/.local/share/applications"; os.makedirs(d, exist_ok=True); os.makedirs(home + "/bin", exist_ok=True); exe = f"{home}/bin/{name}"
        key = f"{d}/{name}.desktop"; open(key, "w").write(f"[Desktop Entry]\nType=Application\nName={name}\nExec={exe}\n")
    subprocess.run(["cc", f"-DSTUB={stub}", f'-DUP="{tmp}/{name}.up"', "-o", exe, src], check=True)
    return key
good, stub = tag + "a", tag + "b"
kgood, kstub = make(good, 0), make(stub, 1)
if not MAC: open(f"{home}/.local/share/applications/hidden.desktop", "w").write(f"[Desktop Entry]\nType=Application\nName={tag}hidden\nExec=/bin/true\nNoDisplay=true\n")
srvdir = os.path.join(tmp, "srv"); agdir = os.path.join(tmp, "agent"); os.mkdir(srvdir); os.mkdir(agdir)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
srv = subprocess.Popen([exe], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
ag = None
def call(ck, path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", 8081, context=TLS, timeout=20)
    c.request("POST" if body is not None else "GET", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, None
def running(n): return os.path.exists(f"{tmp}/{n}.up") and subprocess.run(["pgrep", "-f", f"/{n}$"], capture_output=True).returncode == 0
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.2)
    return False
def start(*more):
    return subprocess.Popen([os.path.join(agdir, "agent"), "--host", "127.0.0.1", "--pin", pin, "--id", "PC-1", "--join-key", join, *more], cwd=agdir,
        env={**os.environ, "HOME": home, "XDG_DATA_HOME": home + "/.local/share"}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
try:
    until(lambda: os.path.exists(os.path.join(srvdir, "agents.json")) and socket.socket().connect_ex(("127.0.0.1", 8081)) == 0)
    pin = pin_from_args(None, os.path.join(srvdir, "server.crt")); join = join_key_from_args(None, os.path.join(srvdir, "agents.json"))
    call("", "/login", {"password": "test-password", "name": "admin"}); adm = call.head.get("Set-Cookie", "").split(";")[0]
    app = lambda **o: call(adm, "/app", {"id": "PC-1", **o})
    online = lambda: any(m["id"] == "PC-1" and m["status"] != "offline" for m in call(adm, "/snapshot")[1]["machines"])
    ag = start(); check("the agent joins", until(online, 15))
    s, j = call(adm, "/apps", {"id": "PC-1"}); keys = {p["key"]: p["name"] for p in j["programs"]} if s == 200 else {}
    check("installed programs are listed", keys.get(kgood) == good and keys.get(kstub) == stub, (s, len(keys)))
    check("a hidden one is not", tag + "hidden" not in keys.values())
    s, j = app(action="launch", app=kgood); check("starting one", s == 200 and until(lambda: running(good)), (s, j))
    s, j = app(action="launch", app=kstub); check("starting another", s == 200 and until(lambda: running(stub)), (s, j))
    s, j = call(adm, "/programs", {"id": "PC-1"}); names = [p["name"] for p in j["programs"]] if s == 200 else []
    check("both are listed as open", good in names and stub in names, names)
    s, j = app(action="quit", app=good); check("quitting closes it", s == 200 and not j["open"] and not running(good), (s, j))
    check("the other one is left alone", running(stub))
    s, j = app(action="quit", app=stub); check("one that does not want to: still open", s == 200 and j["open"] and running(stub), (s, j))
    s, j = app(action="quit", app=stub, force=True); check("forced: closed", s == 200 and not j["open"] and not running(stub), (s, j))
    s, j = app(action="quit", app=stub); check("one that is closed already", s == 200 and not j["open"], (s, j))
    for what in ("/bin/sh", "/usr/bin/true", "sh -c true", kgood + "/../x", "; true"):
        s, j = app(action="launch", app=what); check(f"not installed, not started: {what[-16:]}", s == 502 and "not installed" in j["why"], (s, j))
    s, j = app(action="quit", app="agent"); check("not the agent itself", s == 502 and ag.poll() is None, (s, j))
    s, j = app(action="quit", app="launchd" if MAC else "systemd"); check("not the system", s in (200, 502) and online(), (s, j))
    for b in ({"action": "run", "app": "x"}, {"action": "quit"}, {"action": "launch", "app": "x" * 301}, {"action": "quit", "app": ["x"]}):
        check("bad request refused", app(**b)[0] == 400, b)
    check("unknown computer", call(adm, "/app", {"id": "NO", "action": "quit", "app": "x"})[0] == 404)
    check("without a login", call("", "/app", {"id": "PC-1", "action": "quit", "app": "x"})[0] == 401 and call("", "/apps", {"id": "PC-1"})[0] == 401)
    log = open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
    check("in the log", all(x in log for x in (f'start of "{good}" on PC-1 (done)', f'quit of "{good}" on PC-1 (done)', f'quit of "{stub}" on PC-1 (still open)', f'forced quit of "{stub}" on PC-1 (done)')))
    ag.terminate(); ag.wait(); ag = start("--no-control"); time.sleep(3)
    check("--no-control refuses", until(lambda: app(action="launch", app=kgood)[0] == 403, 15) and not running(good))
    check("and the list", call(adm, "/apps", {"id": "PC-1"})[0] == 403)
finally:
    for p in (ag, srv):
        if p and p.poll() is None: p.terminate(); p.wait()
    if os.environ.get("KEEP"): print(tmp)
    else: shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bool(bad))
