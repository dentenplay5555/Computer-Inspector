#!/usr/bin/env python3
"""Tests polls: a copy of build/server and the real build/agent with a made-up home folder and browser,
this script as the student, and made-up agents. macOS and Linux. Needs ports 8080 and 8081 free, or
two others: CI_PORT=8280 uses 8280 and 8281. Only the Python standard library is used.
"""
import http.client, json, os, re, shutil, signal, socket, subprocess, sys, tempfile, time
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
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-poll-"))
home, srvdir, agdir, fake = (os.path.join(tmp, x) for x in ("home", "srv", "agent", "bin"))
down = os.path.join(home, "Downloads" if sys.platform == "darwin" else "ดาวน์โหลด")
for d in (srvdir, agdir, fake, down, home + "/.config"): os.makedirs(d)
open(home + "/.config/user-dirs.dirs", "w").write('XDG_DOWNLOAD_DIR="$HOME/ดาวน์โหลด"\n')
for n in ("osascript", "notify-send", "open", "xdg-open"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "{n} $*" >> "{tmp}/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe); shutil.copy(os.path.join(BUILD, "agent"), agdir)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ag, hlp = serve(), None, None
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
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def page(path, body=None, **h):
    c = http.client.HTTPConnection("127.0.0.1", where(), timeout=30)
    try:
        c.request("GET" if body is None else "POST", path, json.dumps(body) if body is not None else None, {"Content-Type": "application/json", **h})
        r = c.getresponse(); d = r.read()
    except OSError: return 0, None
    finally: c.close()
    try: return r.status, json.loads(d)
    except ValueError: return r.status, d.decode()
def alog(): return open(os.path.join(tmp, "alog"), encoding="utf8").read() if os.path.exists(os.path.join(tmp, "alog")) else ""
def where(): return int((re.findall(r"127\.0\.0\.1:(\d+)", alog()) or [1])[-1])   # another agent may have 8083
def notes(): return open(os.path.join(tmp, "notices"), encoding="utf8").read() if os.path.exists(os.path.join(tmp, "notices")) else ""
def last(): return (call(adm, "/polls")[1]["polls"] or [None])[0]
def poll(): return (page("/state")[1] or {}).get("poll")
def start(q="ข้อไหนถูก?", opts=("ก", "ข", "ค"), ck=None, **m): return call(ck or adm, "/poll", {"q": q, "opts": list(opts), **(m or {"all": True})})
def agent(): return subprocess.Popen([os.path.join(agdir, "agent"), "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "PC-1", "--join-key", join], cwd=agdir, env={**os.environ, "HOME": home, "PATH": fake + ":" + os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
class Pc:                                    # a made-up one. poll: does it know polls
    def __init__(self, i, poll=True):
        self.a = Agent("127.0.0.1", PORT, pin, i, KeyStore(os.path.join(tmp, i), pin), join).connect(); self.k = 0
        self.a.ws.send(json.dumps({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, "desk": True, "poll": poll}))
        self.a.ws.send(json.dumps({"type": "metrics", "os": "windows", "cpu": 1, "ram": {"per": 1}, "disk": {"per": 1}, "net": {"rx_kbps": 0, "tx_kbps": 0}}))
    def desk(self, f, s=4):                  # the next "desk" that is as wanted
        end = time.time() + s
        while time.time() < end:
            try: m = json.loads(self.a.ws.recv(max(.1, end - time.time())) or "{}")
            except (OSError, ValueError): return None
            if m.get("type") == "desk" and f(m): return m
    def vote(self, p, i):
        self.k += 1; self.a.ws.send(json.dumps({"type": "vote", "n": self.k, "p": p, "i": i}))
        end = time.time() + 5
        while time.time() < end:
            m = json.loads(self.a.ws.recv(5) or "{}")
            if m.get("type") == "ask_ack" and m["n"] == self.k: return m.get("why", "")
os.environ.pop("XDG_DATA_HOME", None); os.makedirs(home + "/Desktop")
cut = home + ("/Desktop/สอบถามคุณครู Ask the teacher.webloc" if sys.platform == "darwin" else "/.local/share/applications/computer-inspector-ask.desktop")
up = lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0
opened = lambda: notes().count("open http://127.0.0.1:")
try:
    check("the server starts on the given ports", until(up))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    check("it says where agents connect", me["port"] == PORT)
    ag = agent(); b, old = Pc("PC-2"), Pc("PC-3", False)
    until(lambda: {"PC-1", "PC-2", "PC-3"} <= {x["id"] for x in call(adm, "/snapshot")[1]["machines"]}, 20); time.sleep(1)
    check("nothing yet", last() is None and call(adm, "/polls")[1]["polls"] == [] and "student's page" not in alog())
    e = lambda **m: (lambda r: (r[0], r[1]["error"]))(call(adm, "/poll", {"q": "x", "opts": ["a", "b"], "all": True, **m}))
    check("bad ones", [e(q=" "), e(q="x" * 301), e(opts=["a"]), e(opts=list("abcdefg")), e(opts=["a", " a "]), e(opts=["a", ""]), e(opts=["a", "b" * 101]), e(opts=7), e(all=False)[0], e(all=False, group="nope")[0], e(all=False, id="nope")[0]]
          == [(400, "no question"), (400, "too long"), (400, "answers"), (400, "answers"), (400, "same"), (400, "answers"), (400, "too long"), (400, "answers"), 400, 404, 404])
    check("a question", start()[0] == 200 and until(lambda: poll() and poll()["q"] == "ข้อไหนถูก?" and poll()["open"] and poll()["mine"] == -1)); pid = last()["id"]
    check("it opens by itself, and a notice", until(lambda: opened() == 1 and "ข้อไหนถูก?" in notes()), notes())
    check("only the poll, no messages and no shortcut", page("/state")[1]["chat"] is False and page("/say", {"text": "x"})[1]["why"] == "off" and not os.path.exists(cut))
    check("others get it, old agents do not", (b.desk(lambda m: m.get("poll")) or {}).get("poll", {}).get("id") == pid and old.desk(lambda m: m["on"] or m.get("poll"), 1.5) is None)
    check("who is missing", until(lambda: sorted(last()["wait"]) == ["PC-1", "PC-2"] and last()["old"] == ["PC-3"]), last())
    check("one at a time", start()[0] == 409)
    check("answers", page("/vote", {"p": pid, "i": 1})[0] == 200 and b.vote(pid, 1) == "" and until(lambda: last()["sums"] == [0, 2, 0] and call(adm, "/snapshot")[1]["polls"]["last"]["sums"] == [0, 2, 0] and last()["wait"] == []) and until(lambda: poll()["mine"] == 1), last())
    check("another answer replaces it", page("/vote", {"p": pid, "i": 2})[0] == 200 and until(lambda: last()["sums"] == [0, 1, 1] and last()["votes"] == {"PC-1": 2, "PC-2": 1}), last())
    check("bad answers", [page("/vote", {"p": pid, "i": 3})[1]["why"], page("/vote", {"p": "0" * 16, "i": 0})[1]["why"], b.vote(pid, -1), b.vote(pid, 10 ** 18), page("/vote", {"p": pid, "i": "1"})[0], page("/vote", {"p": pid, "i": 0}, Origin="https://evil.example")[0]] == ["closed", "closed", "closed", "closed", 404, 403])
    check("no result before the end", "sums" not in poll())
    srv.send_signal(signal.SIGINT); srv.wait(10); srv = serve(); until(up); adm = login("test-password", "admin")
    check("kept after a restart of the server", last()["votes"] == {"PC-1": 2, "PC-2": 1} if until(lambda: last()) else False)
    check("and the page goes on, without opening again", until(lambda: page("/state")[1] and page("/state")[1]["online"] and poll() and poll()["mine"] == 2, 40) and opened() == 1, notes())
    ag.terminate(); ag.wait(10); ag = agent(); check("answered: a new start does not ask again", until(lambda: poll() and poll()["mine"] == 2, 20) and opened() == 1, notes())
    check("the end: the page goes", call(adm, "/poll/end", {"id": pid})[0] == 200 and until(lambda: page("/")[0] == 0) and last()["ended"] > 0 and call(adm, "/poll/end", {"id": pid})[0] == 404)
    b = Pc("PC-2"); time.sleep(.5)
    check("too late", b.vote(pid, 0) == "closed")
    # with the result, for a group
    g = call(adm, "/group", {"name": "แถวหน้า", "ids": ["PC-1"]})[1]["id"]
    check("for a group, with the result", start("สอง", ("yes", "no"), group=g, show=True)[0] == 200 and until(lambda: poll() and poll()["q"] == "สอง") and b.desk(lambda m: m.get("poll"), 1.5) is None); pid = last()["id"]
    check("not for others", b.vote(pid, 0) == "closed")
    check("a computer that comes into the group", call(adm, "/group", {"id": g, "name": "แถวหน้า", "ids": ["PC-1", "PC-2"]})[0] == 200 and b.desk(lambda m: m.get("poll")) is not None and b.vote(pid, 0) == "")
    page("/vote", {"p": pid, "i": 0}); call(adm, "/poll/end", {"id": pid})
    check("the students see the result", until(lambda: poll() and poll().get("sums") == [2, 0] and not poll()["open"]), poll())
    check("messages on as well", call(adm, "/chat/on", {"on": True})[0] == 200 and until(lambda: page("/state")[1]["chat"] is True and os.path.exists(cut)) and poll() is not None)
    check("deleted: gone, the page stays for messages", call(adm, "/poll/delete", {"id": pid})[0] == 200 and until(lambda: poll() is None) and page("/")[0] == 200 and len(call(adm, "/polls")[1]["polls"]) == 1)
    n = opened(); page("/state?front"); start("สาม", ("a", "b"), id="PC-1")
    check("no second tab while the page is in front", until(lambda: poll() and poll()["q"] == "สาม") and not until(lambda: opened() > n, 1.5), notes())
    call(adm, "/chat/on", {"on": False}); check("messages off: the poll stays", until(lambda: page("/state")[1]["chat"] is False and not os.path.exists(cut)) and poll()["q"] == "สาม")
    pid = last()["id"]; r = [page("/vote", {"p": pid, "i": 0})[1].get("why") for _ in range(22)]; check("not too many", r[-1] == "too many", r)
    check("not signed in", call("", "/poll", {"q": "x", "opts": ["a", "b"], "all": True})[0] == 401 and call("", "/polls")[0] == 401)
    check("audit log", all(x in audit() for x in ("poll for all computers: ข้อไหนถูก?", "poll ended, 2 answers: ข้อไหนถูก?", 'poll for group "แถวหน้า": สอง', "poll deleted, 2 answers: สอง")), audit()[-900:])
    print("all good" if not bad else f"{bad} wrong")
finally:
    if ag and ag.poll() is None: ag.terminate(); ag.wait(10)
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    shutil.rmtree(tmp, ignore_errors=True)
sys.exit(bool(bad))
