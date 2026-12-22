#!/usr/bin/env python3
"""Tests accounts and roles on a copy of build/server in a temporary folder.
Needs ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281). Only the Python standard library is used.
"""
import http.client, json, os, shutil, socket, subprocess, sys, tempfile, time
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
tmp = tempfile.mkdtemp(prefix="ci-acc-")
exe = os.path.join(tmp, "server"); shutil.copy(os.path.join(BUILD, "server"), exe)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(tmp, "dashboard"))
AUTH = os.path.join(tmp, "auth.json")
def setpw(pw, *name): return subprocess.run([exe, "--set-password", *name], input=f"{pw}\n{pw}\n", text=True, capture_output=True)
srv = None
def stop(): srv.terminate(); srv.wait()
def start():
    global srv
    srv = subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
    for _ in range(50):
        time.sleep(.2)
        try: call("", "/me"); return
        except OSError: pass
    raise SystemExit("the server did not start:\n" + open(os.path.join(tmp, "log")).read())
def call(ck, path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=15)
    c.request("POST" if body is not None else "GET", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, None
def login(pw, name=None):
    st, j = call("", "/login", {"password": pw, **({"name": name} if name is not None else {})})
    return call.head.get("Set-Cookie", "").split(";")[0] if st == 200 else (st, j)
def until(f, s=8):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.1)
    return False
def err(r): return r[0], (r[1] or {}).get("error")
def audit(): return open(os.path.join(tmp, "audit.log"), encoding="utf8").read()

# path -> the lowest role, as in the README. bodies are empty: allowed ones answer 200, 400 or 404
T, S, A = 1, 2, 3
GET = {"/snapshot": T, "/timeline": T, "/history?id=x": T, "/frame?id=x": T, "/thumb?id=x": T, "/layout.json": T, "/files": T, "/lessons": T, "/network": S, "/inventory": S, "/incidents": S, "/help": T, "/people": T, "/comply": S, "/wear": S, "/software": S, "/users": A, "/updates": A, "/nothing": A}
POST = {"/network/ask": S, "/network/name": S, "/sound": T, "/devices": T, "/comply/rule": S, "/comply/delete": S, "/comply/ask": S, "/shot": T, "/shot/get": T, "/shot/pic": T, "/shot/end": T, "/help/get": T, "/help/set": T, "/incident": S, "/incident/get": S, "/incident/set": S, "/watch": T, "/unwatch": T, "/thumbs": T, "/control": T, "/programs": T, "/file": T, "/file/cancel": T, "/fs": S, "/fs/read": S, "/services": A, "/update": A, "/updates/new": A, "/updates/delete": A, "/wake": T, "/look": S, "/software/item": A, "/software/new": A, "/software/delete": A, "/software/run": S, "/software/cancel": S, "/maint": S, "/bookmark": A, "/bookmark/delete": A, "/bookmark/run": T, "/template": T, "/template/delete": T, "/inventory/get": S, "/inventory/find": S, "/lesson/start": T, "/lesson/pause": T, "/lesson/end": T, "/lesson/get": T, "/lesson/delete": T, "/chat/get": T, "/chat/say": T, "/chat/file": T, "/chat/clear": T, "/chat/on": T, "/chat/hand": T, "/service": A, "/group": T, "/group/delete": T, "/schedule": S, "/schedule/delete": T,
        "/blocklist": S, "/blocklist/delete": S, "/blocklist/run": T, "/meta": T, "/layout.json": T, "/forget": S, "/restore": S, "/revoke": S, "/webfilter": S, "/autostart": S,
        "/notify": A, "/apps": A, "/app": A, "/users/add": A, "/users/set": A, "/users/delete": A, "/nothing": A}
try:
    # a file from before accounts
    setpw("old-password"); u = json.load(open(AUTH))["users"][0]
    check("the first account is the administrator admin", (u["name"], u["role"]) == ("admin", "admin"), u)
    json.dump({"pw": {k: u[k] for k in ("salt", "iter", "hash")}}, open(AUTH, "w"))
    start()
    me = call("", "/me")[1]
    check("one account: no name needed", me["need_name"] is False and "user" not in me and "pin" not in me, me)
    adm = login("old-password")
    me = call(adm, "/me")[1]
    check("the old password is admin's now", (me["user"], me["role"]) == ("admin", "admin") and me["pin"], me)
    add = lambda n, r, p="password-1", mine="old-password", ck=adm: err(call(ck, "/users/add", {"name": n, "role": r, "password": p, "mine": mine}))
    check("own password needed", add("eve", "admin", mine="wrong") == (403, "wrong") and len(call(adm, "/users")[1]["users"]) == 1)
    check("bad ones refused", [add("a b", "teacher")[1], add("ครู", "teacher")[1], add("x", "boss")[1], add("x", "teacher", "short")[1], add("ADMIN", "teacher")[1]] == ["bad name", "bad name", "bad role", "too short", "exists"])
    check("add", add("Somchai", "teacher")[0] == add("it", "staff", "password-2")[0] == 200)
    check("hashes only, and never sent", "password-1" not in open(AUTH).read() and not any(k in json.dumps(call(adm, "/users")[1]) for k in ("hash", "salt")))
    if os.name != "nt": check("auth.json is the owner's only", os.stat(AUTH).st_mode & 0o77 == 0)
    check("now a name is needed", call("", "/me")[1]["need_name"] is True and login("old-password")[0] == 401)
    tea, it = login("password-1", " SOMCHAI "), login("password-2", "it")
    check("another's password does not work", login("password-2", "somchai")[0] == 401)
    for who, ck, lvl in (("teacher", tea, T), ("staff", it, S), ("admin", adm, A)):
        wrong = [f"{p}: {call(ck, p)[0]}" for p, n in GET.items() if (call(ck, p)[0] == 403) != (lvl < n)]
        wrong += [f"POST {p}: {r}" for p, n in POST.items() for r in [err(call(ck, p, {}))] if (r == (403, "role")) != (lvl < n)]
        check(f"every path as {who}", not wrong, wrong)
    # teachers: a list that is there on or off, and a shutdown in the next minutes; plans for later are not theirs
    L = {"id": "", "name": "games", "kind": "all", "target": "", "apps": ["game"], "sites": []}
    b = call(it, "/blocklist", L)[1]["id"]; on = lambda: next((x["on"] for x in call(tea, "/snapshot")[1]["blocklists"]), None)
    until(lambda: on() is True)
    check("a teacher turns a list off and on", call(tea, "/blocklist/run", {"id": b, "on": False})[0] == 200 and until(lambda: on() is False) and call(tea, "/blocklist/run", {"id": b, "on": True})[0] == 200 and until(lambda: on() is True))
    check("but only one that is there", [err(call(tea, "/blocklist/run", {"id": "b99", "on": True}))[0], err(call(tea, "/blocklist/run", {"id": b}))[0], err(call(tea, "/blocklist", {**L, "id": b}))[0]] == [404, 400, 403])
    at = lambda m: dict(zip(("date", "time"), time.strftime("%Y-%m-%d %H:%M", time.localtime(time.time() + m * 60)).split()))
    P = {"id": "", "action": "shutdown", "kind": "all", "target": "", "days": []}
    s1, s2 = call(tea, "/schedule", {**P, **at(5)}), call(it, "/schedule", {**P, **at(90)})
    wk = call(it, "/schedule", {**P, "days": [1], "time": "16:00", "date": ""})
    check("soon, not later and not every week", s1[0] == s2[0] == wk[0] == 200 and [err(call(tea, "/schedule", x))[0] for x in ({**P, **at(90)}, {**P, "days": [1], "time": "16:00", "date": ""}, {**P, "id": s1[1]["id"], **at(5)})] == [403] * 3, (s1, s2, wk))
    check("calls off what happens once", call(tea, "/schedule/delete", {"id": s1[1]["id"]})[0] == call(tea, "/schedule/delete", {"id": s2[1]["id"]})[0] == 200 and err(call(tea, "/schedule/delete", {"id": wk[1]["id"]})) == (403, "role") and call(it, "/schedule/delete", {"id": wk[1]["id"]})[0] == 200)
    call(it, "/blocklist/delete", {"id": b})
    check("no login: nothing", all(call("", p)[0] == 401 for p in GET) and all(call("", p, {})[0] == 401 for p in POST))
    m1, m2 = call(tea, "/me")[1], call(it, "/me")[1]
    check("pin and join key: not for teachers", "pin" not in m1 and "join_key" not in m1 and m2["join_key"], m1)
    time.sleep(1.5)
    n = [call(c, "/snapshot")[1] for c in (tea, it)]
    check("wrong passwords told, but not to teachers", not any(x["kind"] == "login" for x in n[0]["notices"]) and any(x["kind"] == "login" for x in n[1]["notices"]), n)
    call(tea, "/group", {"id": "", "name": "แถวหน้า", "ids": []}); call(tea, "/schedule/delete", {"id": "x"}); call(tea, "/blocklist", {"name": "เกม", "kind": "all", "target": "", "apps": ["game.exe"]})
    a, b = call(it, "/timeline")[1]["entries"], call(tea, "/timeline")[1]["entries"]
    check("the log says who", any(x["by"] == "somchai (127.0.0.1)" and "แถวหน้า" in x["what"] for x in a), a[:3])
    check("a teacher's timeline: no logins or addresses", b and not any(x["cat"] in ("login", "agent", "setup") or "127.0.0.1" in json.dumps(x) for x in b), b[:3])
    check("also when asked for", call(tea, "/timeline?cat=login")[1]["entries"] == [] == call(tea, "/timeline?q=127.0.0.1")[1]["entries"])
    check("refused tries are logged", "somchai (127.0.0.1)  not allowed for this account: /users/add" in audit())
    put = lambda n, ck=adm, **k: err(call(ck, "/users/set", {"name": n, "mine": "old-password", **k}))
    check("a new role counts at once", put("somchai", role="staff")[0] == 200 and call(tea, "/snapshot")[0] == 200 and call.head.get("X-Role") == "staff" and "pin" in call(tea, "/me")[1])
    check("not oneself", put("admin", role="teacher") == put("admin", on=False) == err(call(adm, "/users/delete", {"name": "admin", "mine": "old-password"})) == (400, "self"))
    check("turned off: out at once, and cannot log in", put("somchai", on=False)[0] == 200 and call(tea, "/snapshot")[0] == 401 and login("password-1", "somchai")[0] == 401)
    put("somchai", on=True); tea = login("password-1", "somchai"); tea2 = login("password-1", "somchai")
    check("own password, other browsers out", call(tea, "/password", {"old": "nope-nope", "new": "password-9"})[0] == 403 and call(tea, "/password", {"old": "password-1", "new": ""})[0] == 400
          and call(tea, "/password", {"old": "password-1", "new": "password-9"})[0] == 200 and call(tea, "/snapshot")[0] == 200 and call(tea2, "/snapshot")[0] == 401 and call(it, "/snapshot")[0] == 200)
    check("password set by an administrator: out", put("somchai", password="password-5")[0] == 200 and call(tea, "/snapshot")[0] == 401)
    tea = login("password-5", "somchai")
    check("deleted: out", call(adm, "/users/delete", {"name": "somchai", "mine": "old-password"})[0] == 200 and call(tea, "/snapshot")[0] == 401 and login("password-5", "somchai")[0] == 401)
    # two administrators: one can remove the other, never the last
    add("boss", "admin"); boss = login("password-1", "boss")
    check("the other administrator", err(call(boss, "/users/set", {"name": "admin", "role": "teacher", "mine": "password-1"}))[0] == 200 and call(adm, "/users")[0] == 403)
    stop(); start()
    check("kept after a restart, sessions ended", call(boss, "/snapshot")[0] == 401 and not isinstance(login("password-1", "boss"), tuple))
    # guessing
    t = []
    for n in ("boss", "nobody"):
        for i in range(2):
            t0 = time.time(); login("guess-guess", n); t.append(time.time() - t0)
    check("an unknown name takes as long", max(t) < 3 * min(t), t)
    r = [login("guess-guess", "boss") for _ in range(3)]
    check("locked after 5", r[-1][0] == 429 and login("password-1", "boss")[0] == 429 and not isinstance(login("password-2", "it"), tuple), r)
    r = [login("guess-guess", f"user{i}")[0] for i in range(30)]
    check("and after 30 with other names", r[0] == 401 and r[-1] == 429 and login("password-2", "it")[0] == 429, r)
    check("typed names are not logged", "user7" not in audit() and "wrong password for boss" in audit())
    stop()
    check("--set-password: the first administrator", "boss" in setpw("password-7").stdout)
    check("--set-password name", setpw("password-8", "it").returncode == 0 and setpw("password-8", "nobody").returncode == 1)
    start()
    check("the way back in", not isinstance(login("password-7", "boss"), tuple) and call(login("password-8", "it"), "/me")[1]["role"] == "staff")
    stop(); open(AUTH, "w").write('{"users":[{"name":"x","role":"king"}]}')
    p = subprocess.run([exe, "--set-password"], input="a\na\n", text=True, capture_output=True)
    check("a damaged file opens nothing", p.returncode == 1 and "damaged" in p.stderr, p)
    print("all good" if not bad else f"{bad} wrong")
finally:
    if srv and srv.poll() is None: stop()
    shutil.rmtree(tmp)
sys.exit(bool(bad))
