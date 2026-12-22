#!/usr/bin/env python3
"""Tests assignments: a copy of build/server and the real build/agent with a made-up home folder, and
this script as the student's browser and the teacher. macOS and Linux. Needs ports 8080, 8081 and one of
8083 to 8092 free (CI_PORT=8280: 8280 and 8281). Only the Python standard library is used.
"""
import http.client, json, os, re, shutil, signal, socket, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
for port in (PORT, HTTP):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-work-"))
srvdir, fake = os.path.join(tmp, "srv"), os.path.join(tmp, "bin")
for d in (srvdir, fake): os.makedirs(d)
for n in ("osascript", "notify-send", "zenity", "kdialog", "xdg-open", "open"):
    open(f"{fake}/{n}", "w").write(f'#!/bin/sh\necho "{n} $*" >> "$HOME/notices"\n'); os.chmod(f"{fake}/{n}", 0o755)
exe = os.path.join(srvdir, "server"); shutil.copy(os.path.join(BUILD, "server"), exe)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(srvdir, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=srvdir, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv, ags = serve(), {}
def call(path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("GET" if body is None else "POST", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": call.ck})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, d
call.ck = ""
def login(): call("/login", {"password": "test-password", "name": "admin"}); call.ck = call.head.get("Set-Cookie", "").split(";")[0]
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.1)
    return False
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def start(pc):
    home = os.path.join(tmp, pc); os.makedirs(home + "/Desktop", exist_ok=True); d = os.path.join(home, "agent"); os.makedirs(d, exist_ok=True)
    if not os.path.exists(d + "/agent"): shutil.copy(os.path.join(BUILD, "agent"), d)
    log = os.path.join(tmp, pc + ".log"); open(log, "w").close()
    env = {**os.environ, "HOME": home, "PATH": fake + ":" + os.environ["PATH"], "DBUS_SESSION_BUS_ADDRESS": "unix:path=/nonexistent"}; env.pop("XDG_DATA_HOME", None)
    ags[pc] = subprocess.Popen([d + "/agent", "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", pc, "--join-key", join], cwd=d, env=env, stdin=subprocess.DEVNULL, stdout=open(log, "a"), stderr=subprocess.STDOUT)
def port(pc):
    m = re.findall(r"student's page: http://127.0.0.1:(\d+)", open(os.path.join(tmp, pc + ".log"), encoding="utf8").read()); return int(m[-1]) if m else 0
def page(pc, path, body=None, raw=None, **h):
    c = http.client.HTTPConnection("127.0.0.1", port(pc) or 1, timeout=30)
    hd = {"Content-Type": "application/json" if raw is None else "application/octet-stream", **{k.replace("_", "-"): str(v) for k, v in h.items()}}
    try:
        c.request("GET" if body is None and raw is None else "POST", path, raw if raw is not None else json.dumps(body) if body is not None else None, hd)
        r = c.getresponse(); return r.status, json.loads(r.read())
    except (OSError, ValueError): return 0, {}
    finally: c.close()
def seen(pc): return page(pc, "/state")[1].get("works", [])
def hand(pc, w, student, name, data, part=None):
    r = page(pc, "/hand-in", {"w": w, "student": student, "name": name, "size": len(data)})
    if r[0] != 200: return r[1].get("why", "?")
    for at in range(0, len(data) if part is None else part, 1048576):
        a = page(pc, "/piece", raw=data[at:at + 1048576], X_File=r[1]["f"], X_At=at)
        if a[0] != 200: return a[1].get("why", "?")
    return ""
def work(i): return call("/work/get", {"id": i})[1]["work"]
def names(i): return sorted((f["pc"], f["student"], f["name"]) for f in work(i)["files"])
def fetch(i, f):
    out = b""
    while len(out) < f["size"]:
        s, d = call("/work/file", {"id": i, "f": f["f"], "at": len(out)})
        if s != 200: return None
        out += d if isinstance(d, bytes) else json.dumps(d).encode()
    return out
def stored(): return [n for n in os.listdir(os.path.join(srvdir, "assignments")) if len(n) == 16]
def soon(sec): t = time.localtime(time.time() + sec); return {"date": time.strftime("%Y-%m-%d", t), "time": time.strftime("%H:%M", t)}
try:
    check("the server starts", until(lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0))
    check("not without signing in", call("/works")[0] == 401)
    login(); me = call("/me")[1]; pin, join = me["pin"], me["join_key"]
    start("PC-1"); start("PC-2")
    ids = lambda: {m["id"] for m in call("/snapshot")[1]["machines"]}
    check("two computers", until(lambda: ids() == {"PC-1", "PC-2"}, 20)); time.sleep(1)
    check("wrong ones are refused", [call("/work", b)[1]["error"] for b in ({"title": " ", "all": True}, {"title": "x" * 101, "all": True}, {"title": "A", "all": True, "date": "2020-01-01", "time": "10:00"}, {"title": "A", "all": True, "lesson": True}, {"title": "A", "group": "no"})] == ["no title", "too long", "bad time", "no session", "unknown group"])
    s, j = call("/work", {"title": "เรียงความ 1", "text": "One page\nabout your town", "all": True}); a = j["work"]["id"]
    check("an assignment", s == 200 and j["work"]["got"] == 0 and j["work"]["of"] == 2 and j["work"]["missing"] == ["PC-1", "PC-2"] and not j["work"]["old"], j)
    check("both students see it, although messages are off", until(lambda: all(port(p) and [w["title"] for w in seen(p)] == ["เรียงความ 1"] for p in ("PC-1", "PC-2"))) and page("PC-1", "/state")[1]["chat"] is False)
    note = os.path.join(tmp, "PC-1", "notices")
    check("they are told", until(lambda: os.path.exists(note) and "เรียงความ 1" in open(note, encoding="utf8").read()))
    check("not that they may write messages", "send messages" not in open(note, encoding="utf8").read())
    check("no name, no file", hand("PC-1", a, "  ", "a.txt", b"x") == "student" and hand("PC-1", a, "Mali", "a.txt", b"") == "size")
    big = os.urandom(2500000)
    check("a file in pieces", hand("PC-1", a, "Mali Dee", "essay.docx", big) == "" and names(a) == [("PC-1", "Mali Dee", "essay.docx")])
    check("the student sees it", until(lambda: [f["name"] for f in seen("PC-1")[0]["files"]] == ["essay.docx"]) and seen("PC-2")[0]["files"] == [])
    w = work(a)
    check("who submitted and who did not", w["got"] == 1 and w["of"] == 2 and w["missing"] == ["PC-2"] and not w["late"])
    check("the same bytes come out", fetch(a, w["files"][0]) == big)
    check("handed in again: replaced", hand("PC-1", a, "Mali Dee", "essay.docx", b"second") == "" and len(names(a)) == 1 and fetch(a, work(a)["files"][0]) == b"second" and len(stored()) == 1)
    check("another student on the same computer replaces nothing", hand("PC-1", a, "Somchai", "essay.docx", b"other") == "" and len(names(a)) == 2)
    check("names that are safe for a file", hand("PC-2", a, "../A/B:C", "..\\..\\x?.txt", b"1") == "" and [n for n in names(a) if n[0] == "PC-2"][0][1:] == ("_A_B_C", "x_.txt"), names(a))
    check("a half file does not count", hand("PC-2", a, "Half", "half.bin", big, 1048576) == "" and "Half" not in str(names(a)))
    for i in range(18): hand("PC-1", a, "Mali Dee", f"{i}.txt", b"1")
    check("20 files at most", hand("PC-1", a, "Mali Dee", "one more.txt", b"1") == "too many files" and hand("PC-1", a, "Mali Dee", "essay.docx", b"third") == "", len(names(a)))
    g = call("/group", {"name": "Two", "ids": ["PC-2"]})[1]; gid = g.get("id") or g["group"]["id"]
    b = call("/work", {"title": "For the group", "group": gid, **soon(3600)})[1]["work"]["id"]
    check("only for its group", until(lambda: len(seen("PC-2")) == 2) and len(seen("PC-1")) == 1 and hand("PC-1", b, "Mali", "a.txt", b"x") == "work closed")
    r = call("/work/remind", {"id": b})[1]
    check("a reminder to those without a file", r["sent"] == 1 and r["of"] == 1 and until(lambda: "Please submit" in open(os.path.join(tmp, "PC-2", "notices"), encoding="utf8").read()), r)
    over = lambda: [(x["title"], x["got"], x["of"]) for x in call("/snapshot")[1]["works"]["open"]]
    check("in the overview", until(lambda: over() == [("For the group", 0, 1), ("เรียงความ 1", 2, 2)], 4), over())
    check("closed", call("/work/close", {"id": a, "on": True})[1]["work"]["open"] is False and until(lambda: page("PC-1", "/state")[0] == 0) and hand("PC-2", a, "Mali Dee", "late.txt", b"x") == "work closed")
    check("no reminder for a closed one", call("/work/remind", {"id": a})[0] == 409)
    check("opened again", call("/work/close", {"id": a, "on": False})[0] == 200 and until(lambda: len(seen("PC-1")) == 1))
    # the deadline. it is set to the minute: the server's file is changed while it is off
    srv.send_signal(signal.SIGTERM); srv.wait(10)
    f = os.path.join(srvdir, "assignments", "log.json"); l = json.load(open(f, encoding="utf8"))
    for x in l:
        if x["id"] == b: x["due"] = int(time.time() * 1000) - 5000
        if x["id"] == a: x["due"] = int(time.time() * 1000) + 12000; x["hard"] = True
    json.dump(l, open(f, "w"))
    srv = serve(); until(lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0); login()
    check("all is there after a restart, the half file is not", len(names(a)) == 21 and len(stored()) == 21, (len(names(a)), len(stored())))
    until(lambda: page("PC-2", "/state")[1].get("online") and len(seen("PC-2")) == 2, 20)
    check("late", hand("PC-2", b, "Nok", "n.txt", b"n") == "" and work(b)["files"][0]["late"] and work(b)["late"] == 1)
    check("closed by its deadline", until(lambda: not work(a)["open"], 15) and hand("PC-2", a, "Mali Dee", "late.txt", b"x") == "work closed")
    # the class session
    check("a session", call("/lesson/start", {"name": "Science", "kind": "all"})[0] == 200)
    c = call("/work", {"title": "In class", "all": True, "lesson": True})[1]["work"]["id"]
    until(lambda: any(w["id"] == c for w in seen("PC-1"))); hand("PC-1", c, "Mali Dee", "c.txt", b"c")
    rep = call("/lesson/end", {})[1]["lesson"]["works"]
    check("it ends with the session and is in the report", len(rep) == 1 and rep[0]["title"] == "In class" and [x["student"] for x in rep[0]["files"]] == ["Mali Dee"] and rep[0]["missing"] == ["PC-2"] and not work(c)["open"] and work(b)["open"], rep)
    check("in the log, downloads once", 'assignment "In class"' in audit() and "Mali Dee" in audit() and audit().count('files of assignment "เรียงความ 1" downloaded') == 1)
    check("deleted with its files", call("/work/delete", {"id": a})[0] == 200 and call("/work/get", {"id": a})[0] == 404 and len(stored()) == 2)
    call("/work/close", {"id": b, "on": True})
    check("the page closes with the last one", until(lambda: page("PC-1", "/state")[0] == 0 and page("PC-2", "/state")[0] == 0))
finally:
    for p in [srv, *ags.values()]:
        p.terminate()
        try: p.wait(5)
        except subprocess.TimeoutExpired: p.kill()
    if bad: print("kept:", tmp)
    else: shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
