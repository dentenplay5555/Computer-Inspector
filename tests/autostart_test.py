#!/usr/bin/env python3
"""Tests agents that start by themselves: a copy of build/server and the real build/agent, with a
made-up home folder, so nothing is entered on this computer. What was entered there is then run the
way the system does it. macOS and Linux, not as root. Needs a network address of this computer
(CI_ADDR= to choose it) and ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281).
Only the Python standard library is used.
"""
import http.client, json, os, plistlib, re, shutil, socket, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, pin_from_args, join_key_from_args
if os.geteuid() == 0: sys.exit("not as root: this is about a student's account")
MAC = sys.platform == "darwin"
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
for port in (PORT, HTTP):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
def address():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as k:
        try: k.connect(("192.0.2.1", 9)); return k.getsockname()[0]
        except OSError: return ""
ADDR = os.environ.get("CI_ADDR") or address()
if not ADDR or ADDR.startswith("127."): sys.exit("this needs a network address; give one with CI_ADDR=")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-start-"))
home, srvdir, agdir, fake = os.path.join(tmp, "home"), os.path.join(tmp, "srv"), os.path.join(tmp, 'a "b" $c %d ก&ข'), os.path.join(tmp, "bin")
for d in (srvdir, agdir, fake, home + "/Desktop"): os.makedirs(d)
for n in ("osascript", "notify-send", "systemctl"):
    open(f"{fake}/{n}", "w").write("#!/bin/sh\nexit 1\n"); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ag = serve(), None
def call(ck, path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("POST" if body is not None else "GET", path, json.dumps(body) if body is not None else None, {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, None
def login():
    until(up); call("", "/login", {"password": "test-password", "name": "admin"}); return call.head.get("Set-Cookie", "").split(";")[0]
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.1)
    return False
up = lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0
def pc(): return next((x for x in call(adm, "/snapshot")[1]["machines"] if x["id"] == "PC-1"), {})
def state(a, why=""): return until(lambda: (pc().get("as"), pc().get("as_why")) == (a, why))
alive = lambda: pc().get("age", 9999) < 1500
ENV = {**{k: v for k, v in os.environ.items() if not k.startswith("XDG_")}, "HOME": home, "PATH": fake + ":" + os.environ["PATH"], "XDG_CURRENT_DESKTOP": "GNOME"}
def run(cmd, cwd, **env): return subprocess.Popen(cmd, cwd=cwd, env={**ENV, **env}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
def agent(*more, host=ADDR, **env):
    return run([os.path.join(agdir, "agent"), "--host", host, "--port", str(PORT), "--pin-file", "../srv/server.crt", "--id", "PC-1", "--join-key", join, *more], agdir, **env)
def end():
    if ag and ag.poll() is None: ag.terminate(); ag.wait()
ENTRY = home + ("/Library/LaunchAgents/com.computer-inspector.agent.plist" if MAC else "/.config/autostart/computer-inspector-agent.desktop")
there = lambda: os.path.exists(ENTRY)
def command():
    if MAC: return plistlib.load(open(ENTRY, "rb"))["ProgramArguments"]
    line = next(l[5:] for l in open(ENTRY, encoding="utf8").read().splitlines() if l.startswith("Exec="))
    # as desktops read it: the escapes of the file, then the quotes, then %%
    return [re.sub(r"\\(.)", r"\1", a).replace("%%", "%") for a in re.findall(r'"((?:\\.|[^"\\])*)"', line.replace("\\\\", "\\"))]
try:
    adm = login()
    pin, join = pin_from_args(None, srvdir + "/server.crt"), join_key_from_args(None, srvdir + "/agents.json")
    check("on by default", until(lambda: call(adm, "/snapshot")[1].get("autostart") is True))
    ag = agent()
    check("entered", state("on") and there(), pc())
    cmd = command()
    check("its own program, whatever its folder is called", cmd[0] == os.path.join(agdir, "agent"), cmd)
    check("the pin instead of the file, and no join key", cmd[cmd.index("--pin") + 1] == pin and join not in open(ENTRY, encoding="utf8").read() and "--pin-file" not in cmd, cmd)
    if MAC:
        p = plistlib.load(open(ENTRY, "rb")); check("starts when signing in", p.get("RunAtLoad") is True and subprocess.run(["plutil", "-lint", ENTRY], capture_output=True).returncode == 0, p)
    elif shutil.which("desktop-file-validate"):
        r = subprocess.run(["desktop-file-validate", ENTRY], capture_output=True, text=True); check("a proper desktop file", r.returncode == 0, r.stdout)
    two = agent(); check("a second one says so and ends", two.wait(20) == 4 and ag.poll() is None, two.returncode)
    end(); check("ended", until(lambda: pc().get("age", 0) > 2500))
    ag = run(cmd, "/"); check("what was entered starts it", until(alive) and ag.poll() is None, cmd)
    check("and stays entered the same", state("on") and command() == cmd, command())
    check("off", call(adm, "/autostart", {"on": False})[0] == 200 and until(lambda: not there()) and state("off"), pc())
    check("nonsense is refused", call(adm, "/autostart", {})[0] == 400 and call("", "/autostart", {"on": True})[0] == 401)
    srv.terminate(); srv.wait(); srv = serve(); adm = login()
    check("off after a restart of the server", until(lambda: pc().get("as") == "off", 20) and call(adm, "/snapshot")[1].get("autostart") is False and not there(), pc())
    check("on again", call(adm, "/autostart", {"on": True})[0] == 200 and state("on") and there(), pc())
    log = open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
    check("audit log", "agents start by themselves: off" in log and "agents start by themselves: on" in log)
    end(); os.remove(ENTRY)
    for o in ("--no-autostart", "--no-control"):
        ag = agent(o); check(f"{o}: not entered, and shown", state("off", o[2:]) and not there(), pc()); end()
    ag = agent(host="127.0.0.1"); check("the server's own computer is left out", state("own", "own") and not there(), pc()); end()
    if not MAC:
        ag = agent(XDG_CURRENT_DESKTOP="Hyprland"); check("a desktop that starts nothing is shown", state("off", "no autostart"), pc()); end()
finally:
    end(); srv.terminate(); srv.wait()
    if bad: print("left for a look:", tmp)
    else: shutil.rmtree(tmp)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bad > 0)
