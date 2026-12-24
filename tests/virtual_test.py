#!/usr/bin/env python3
"""Tests the virtual agents of test.sh: that they do what today's agent does, against a copy of
build/server. macOS and Linux. Needs ports 8080 and 8081 free, or two others: CI_PORT=8280 uses
8280 and 8281. Only the Python standard library is used.
"""
import http.client, json, os, re, shutil, signal, socket, subprocess, sys, tempfile, time
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
from ciproto import BUILD, TLS
from virtual_agents import Pc
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)

# what the real agent says about itself, from its source: something new there is missing here
said = {}
class Say(Pc):
    def put(self, m): said.update(m)
Say("", 0, "", "X", None, None, osname="windows", seed=1, role="normal").head()
real = set(re.findall(r'\ba\["(\w+)"\]=', re.search(r"auto send_head=.*?\n  \};", open(os.path.join(here, "../agent/main.cpp"), encoding="utf8").read(), re.S)[0]))
check("they know every feature of agent/main.cpp", len(real) > 10 and real - {"lock_text", "mac", "update_failed"} <= set(said), real - set(said))

PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
for port in (PORT, HTTP):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-virtual-")); srvdir = os.path.join(tmp, "srv"); os.makedirs(srvdir)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe)
shutil.copytree(os.path.join(here, "../dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, sh = serve(), None
def call(ck, path, body=None, raw=None, **h):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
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
def picture(path):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=10); c.request("GET", path, headers={"Cookie": adm}); r = c.getresponse(); d = r.read(); c.close()
    return d if r.status == 200 else b""
def font(p):                                 # before logging in, as the login page needs it too
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=10); c.request("GET", p); r = c.getresponse(); return r.status, r.getheader("Content-Type"), r.read()
until(lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0)
FD = os.path.join(BUILD, "..", "dashboard", "fonts"); fs = sorted(f for f in os.listdir(FD) if f.endswith(".woff2"))
page = open(os.path.join(FD, "..", "index.html"), encoding="utf8").read()
check("fonts: all served as they are, and used by the page", len(fs) == 6 and all(font("/fonts/" + f) == (200, "font/woff2", open(os.path.join(FD, f), "rb").read()) and f"/fonts/{f}" in page for f in fs), fs)
check("fonts: nothing else is", all(font(p)[0] != 200 for p in ("/fonts/", "/fonts/.woff2", "/fonts/LICENSE.txt", "/fonts/../index.html", "/fonts/..%2f..%2fauth.json", "/fonts/../../auth.json", "/fonts/x.woff2")))
def pcs(): return {m["id"]: m for m in call(adm, "/snapshot")[1]["machines"]}
def control(i, a, text=""): return call(adm, "/control", {"id": i, "action": a, "text": text})
def app(**o): return call(adm, "/app", {"id": "A-01", **o})
def programs(): return [p["name"] for p in (call(adm, "/programs", {"id": "A-01"})[1] or {}).get("programs", [])]
try:
    check("the server starts", until(lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0))
    adm = login("test-password", "admin")
    signal.signal(signal.SIGINT, signal.default_int_handler)   # started with & it would be ignored, below too
    out = open(os.path.join(tmp, "out"), "w")
    sh = subprocess.Popen([os.path.join(here, "../test.sh"), "--port", str(PORT), "--pin-file", f"{srvdir}/server.crt", "--join-key-file", f"{srvdir}/agents.json",
                           "--key-file", f"{tmp}/keys.json", "--seed", "1", "--offline-after", "6"], stdout=out, stderr=subprocess.STDOUT)
    check("13 computers", until(lambda: len(pcs()) == 13, 15), len(pcs())); time.sleep(1.5)
    m = pcs()["A-01"]
    check("the card: lock, restrictions, focus mode, files", m["locked"] is False and m["block"] and m["focus"] == "" and m["fs"] and not m["remote"], m)
    call(adm, "/thumbs", {}); time.sleep(3); t = call(adm, "/thumbs", {})[1]
    check("none is an older version", t["old"] == [] and t["none"] == [] and t["refused"] == [], t)
    check("every card has a picture", len(t["ver"]) >= 12 and picture("/thumb?id=A-01")[:2] == b"\xff\xd8", t["ver"])
    call(adm, "/watch", {"id": "A-01"}); one = until(lambda: picture("/frame?id=A-01")) and picture("/frame?id=A-01")
    check("the screen moves", one and until(lambda: picture("/frame?id=A-01") not in (b"", one), 5)); call(adm, "/unwatch", {"id": "A-01"})
    t0 = time.time(); r = control("A-01", "message", "สวัสดี"); check("a message, at once", r[0] == 200 and time.time() - t0 < .9, (r, time.time() - t0))
    check("locked", control("A-01", "lock", "ฟังทางนี้")[0] == 200 and until(lambda: pcs()["A-01"]["locked"])); time.sleep(2.2)
    check("unlocked", control("A-01", "unlock")[0] == 200 and until(lambda: not pcs()["A-01"]["locked"]))
    r = call(adm, "/control", {"ids": ["A-01", "A-02", "nobody"], "action": "message", "text": "x"}); time.sleep(2.2)
    check("some of them", r[0] == 200 and sorted(r[1]["done"]) == ["A-01", "A-02"] and r[1]["failed"] == [], r)
    log = lambda: open(f"{srvdir}/audit.log", encoding="utf8").read()
    check("wrong ones", [call(adm, "/control", b)[0] for b in ({"ids": ["nobody"], "action": "lock"}, {"ids": [], "action": "lock"}, {"ids": "A-01", "action": "lock"}, {"id": "A-01", "action": "poweroff"}, {"id": "nobody", "action": "reboot"})] == [404, 400, 400, 400, 404])
    # here every agent is on the server's own computer: alone it can be restarted, but not along with others
    r = call(adm, "/control", {"ids": ["A-01", "A-02"], "action": "reboot"}); n = call(adm, "/control", {"all": True, "action": "shutdown"})
    check("the server's computer is left out", r[0] == 200 and r[1]["done"] == [] and [x["st"] for x in r[1]["failed"]] == [423, 423] and n[1]["done"] == [] and {x["st"] for x in n[1]["failed"]} <= {423}, (r, n))
    check("nothing was closed", all(pcs()[i]["status"] != "offline" for i in ("A-01", "A-02", "B-01")))
    r = control("B-06", "shutdown"); check("shut down at once", r[0] == 200 and until(lambda: "event off B-06" in log()) and "B-06: shut down" in open(f"{tmp}/out", encoding="utf8").read(), r)
    check("off", until(lambda: pcs()["B-06"]["status"] == "offline", 45) and control("B-06", "shutdown")[0] == 409)
    r = control("B-05", "reboot"); check("restarted at once", r[0] == 200 and until(lambda: "event restart B-05" in log()) and until(lambda: "event on B-05" in log(), 30), r)
    check("in the audit log", "shutdown B-06 (done)" in log() and "reboot B-05 (done)" in log() and "reboot A-01, A-02 (0 of 2 done" in log())
    e = call(adm, "/timeline?cat=control")[1]["entries"]; check("and in the timeline", any(x["what"].startswith("reboot B-05") for x in e), e[:3])
    check("programs", len(programs()) == 2 and len(call(adm, "/apps", {"id": "A-01"})[1]["programs"]) == 6, programs())
    r = app(action="launch", app="krita"); check("one starts", r[0] == 200 and "krita" in programs(), (r, programs()))
    r = app(action="quit", app="krita"); check("and ends", r[0] == 200 and not r[1]["open"] and "krita" not in programs(), r)
    p = programs()[0]; r = call(adm, "/blocklist", {"id": "", "name": "x", "kind": "pc", "target": "A-01", "apps": [p], "sites": [], "on": True})
    check("a restricted one is closed and told", r[0] == 200 and until(lambda: p not in programs(), 5) and "blocked on A-01: " + p in open(f"{srvdir}/audit.log", encoding="utf8").read(), r)
    s, j = call(adm, "/file", {"name": "a.txt", "size": 5, "id": "A-01"}); call(adm, "/file/data", raw=b"hello", X_File=j["f"], X_At=0)
    check("a file arrives", until(lambda: next(x for x in call(adm, "/files")[1]["files"] if x["f"] == j["f"])["done"] == 1), j)
    s, j = call(adm, "/fs", {"id": "A-01", "op": "list", "path": ""}); check("the file manager says why not", s != 200 and s != 504, (s, j))
    s, j = call(adm, "/poll", {"q": "?", "opts": ["a", "b"], "all": True}); last = lambda: call(adm, "/polls")[1]["polls"][0]
    check("all can be asked, and they answer", s == 200 and last()["old"] == [] and until(lambda: len(last()["votes"]) >= 11, 20), last())
    call(adm, "/chat/on", {"on": True}); chat = lambda i: call(adm, "/snapshot")[1]["chat"]["pcs"].get(i, {})
    check("a raised hand and a message", until(lambda: chat("B-01").get("hand") and chat("B-02").get("all"), 12), (chat("B-01"), chat("B-02")))
    check("A-04 is offline", not any(x == "A-04" for x in last()["wait"]))
    sh.send_signal(signal.SIGINT); check("ctrl+c ends them", sh.wait(5) == 0)
    o = open(f"{tmp}/out", encoding="utf8").read(); check("no errors", "Traceback" not in o and "Cannot reach" not in o, o[-600:])
finally:
    for x in (sh, srv):
        if x and x.poll() is None: x.terminate(); x.wait(10)
    shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bool(bad))
