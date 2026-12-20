#!/usr/bin/env python3
"""Tests the file manager: a copy of build/server, the real build/agent with a made-up home folder and
the real build/helper, which runs as whoever starts this. Only touches its own temporary folder.
macOS and Linux. Needs ports 8080 and 8081 free. Only the Python standard library is used.
"""
import hashlib, http.client, json, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore, pin_from_args, join_key_from_args
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
if os.geteuid() == 0: sys.exit("not as root: this tests what an ordinary user may do")
for port in (8080, 8081):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-man-"))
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
def info(f): return next((x for x in call(adm, "/files")[1]["files"] if x["f"] == f), {})
def audit(): return open(os.path.join(srvdir, "audit.log"), encoding="utf8").read()
def env(): return {**{k: v for k, v in os.environ.items() if not k.startswith("XDG_")}, "HOME": home, "CFFIXED_USER_HOME": home, "PATH": fake + ":" + os.environ["PATH"]}
def start(*more):
    return subprocess.Popen([os.path.join(agdir, "agent"), "--host", "127.0.0.1", "--pin", pin, "--id", "PC-1", "--join-key", join, *more], cwd=agdir, env=env(), stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "alog"), "a"), stderr=subprocess.STDOUT)
def starth():
    open(tmp + "/helper.join", "w").write(join)
    return subprocess.Popen([os.path.join(BUILD, "helper"), "--pin", pin, "--id", "PC-1", "--key-file", tmp + "/helper.key", "--join-file", tmp + "/helper.join"], env=env(), stdin=subprocess.DEVNULL, stdout=open(os.path.join(tmp, "hlog"), "a"), stderr=subprocess.STDOUT)
def fs(op, path="", ck=None, full=False, **more): return call(ck or adm, "/fs", {"id": "PC-1", "op": op, "path": path, "full": full, **more})
def names(path, **k): r = fs("list", path, **k); return [x["name"] for x in r[1].get("list", [])] if r[0] == 200 else r
def get(path, ck=None, full=False):
    out, size = b"", None
    while size is None or len(out) < size:
        c = http.client.HTTPSConnection("127.0.0.1", 8081, context=TLS, timeout=30)
        c.request("POST", "/fs/read", json.dumps({"id": "PC-1", "path": path, "at": len(out), "full": full}), {"Content-Type": "application/json", "Cookie": ck or adm})
        r = c.getresponse(); d = r.read(); c.close()
        if r.status != 200: return r.status, json.loads(d)
        size = int(r.getheader("X-Size")); out += d
    return out
def machine(): return next((x for x in call(adm, "/snapshot")[1]["machines"] if x["id"] == "PC-1"), {})
def put(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True); open(path, "wb").write(data); return path
def read(path): return open(path, "rb").read() if os.path.exists(path) else None
why = lambda r: (r[1] or {}).get("why")
work = os.path.join(home, "งาน")
try:
    check("the server starts", until(lambda: socket.socket().connect_ex(("127.0.0.1", 8081)) == 0))
    adm = login("test-password", "admin"); me = call(adm, "/me")[1]; pin, join = me["pin"], me["join_key"]
    for n, r in (("it", "staff"), ("kru", "teacher")): check(f"account {n}", call(adm, "/users/add", {"name": n, "role": r, "password": "test-password-2", "mine": "test-password"})[0] == 200)
    it, kru = login("test-password-2", "it"), login("test-password-2", "kru")
    os.makedirs(work)
    ag = start()
    check("the agent offers it", until(lambda: machine().get("fs") is True, 15), machine()); check("and no helper does", machine().get("hfs") is False)

    r = fs("list"); places = {x["kind"]: x["path"] for x in r[1].get("places", [])}
    check("places to start from", r[0] == 200 and places.get("home") == home and places.get("drive") == "/" and r[1].get("trash") is True, r)
    check("teachers may not", fs("list", ck=kru)[0] == 403 and call(kru, "/fs/read", {"id": "PC-1", "path": "/etc/hosts"})[0] == 403)
    check("IT staff may, but not with full rights", fs("list", ck=it)[0] == 200 and fs("list", ck=it, full=True)[0] == 403)
    check("nobody without a login", fs("list", ck="x=y")[0] == 401)
    check("full rights need the helper", fs("list", full=True)[0] == 409)

    big = os.urandom(3 * 1024 * 1024 + 77)
    put(work + "/a.txt", b"hello"); put(work + "/ไฟล์ big.bin", big); put(work + "/.hid", b""); put(work + "/sub/in/deep.txt", b"deep"); os.symlink("/etc", work + "/link")
    r = fs("list", work)[1]; by = {x["name"]: x for x in r["list"]}
    check("a folder", r["path"] == work and r["up"] == home and r["free"] > 0 and [x["name"] for x in r["list"]][:2] == ["link", "sub"], r)
    check("sizes, times, hidden, links", by["a.txt"]["size"] == 5 and abs(by["a.txt"]["time"] / 1000 - time.time()) < 60 and by[".hid"].get("hid") and by["link"].get("link") and by["sub"].get("dir") and not by["a.txt"].get("link"), by)
    check("no such folder", why(fs("list", work + "/no")) == "not there any more" and why(fs("list", "a/b")) == "bad path" and why(fs("list", work + "/a.txt")) == "not a folder")
    check("download", get(work + "/a.txt") == b"hello" and get(work + "/ไฟล์ big.bin") == big and get(work + "/.hid") == b"")
    check("no folder and no device as a file", get(work + "/sub")[0] == 502 and get("/dev/zero")[0] == 502)
    check("new folder", fs("mkdir", work, name="ใหม่")[0] == 200 and os.path.isdir(work + "/ใหม่") and why(fs("mkdir", work, name="ใหม่")) == "exists")
    check("names that are paths are refused", all(why(fs("mkdir", work, name=n)) == "bad name" and why(fs("rename", work + "/a.txt", name=n)) == "bad name" for n in ("../x", "a/b", "..", "\n")))
    check("rename", fs("rename", work + "/a.txt", name="b.txt")[0] == 200 and read(work + "/b.txt") == b"hello" and not os.path.exists(work + "/a.txt"))
    check("rename overwrites nothing", why(fs("rename", work + "/b.txt", name=".hid")) == "exists" and read(work + "/b.txt") == b"hello")
    r = fs("copy", paths=[work + "/b.txt", work + "/sub", work + "/link"], to=work + "/ใหม่")
    check("copy", r[1].get("done") == 3 and read(work + "/ใหม่/sub/in/deep.txt") == b"deep" and os.path.islink(work + "/ใหม่/link"), r)
    r = fs("copy", paths=[work + "/b.txt"], to=work); check("a copy beside it gets another name", r[1].get("done") == 1 and read(work + "/b (2).txt") == b"hello", r)
    r = fs("move", paths=[work + "/b (2).txt", work + "/gone"], to=work + "/sub")
    check("move, and what did not work is told", r[1].get("done") == 1 and r[1]["bad"] == [{"name": "gone", "why": "not there any more"}] and read(work + "/sub/b (2).txt") == b"hello" and not os.path.exists(work + "/b (2).txt"), r)
    r = fs("copy", paths=[work + "/sub"], to=work + "/sub/in"); check("not into itself", r[1].get("done") == 0 and "itself" in r[1]["bad"][0]["why"], r)
# only asked for things an ordinary user could not do even if this check were broken
    check("the system stays", why(fs("rename", "/usr/bin", name="ci-x")) == "system folder" and "whole drive" in (why(fs("rename", "/", name="ci-x")) or "") and os.path.isdir("/usr/bin"))
    if sys.platform != "darwin" and not shutil.which("gio"): print("skip  recycle bin: no gio here")
    else:
        tr = f"ci-trash-{os.getpid()}.txt"; put(f"{work}/{tr}"); r = fs("delete", paths=[f"{work}/{tr}"])
        check("delete goes to the recycle bin", r[1].get("done") == 1 and not os.path.exists(f"{work}/{tr}"), r)
        where = [os.path.join(d, n) for d, _, f in os.walk(home) for n in f if n == tr]
        if sys.platform == "darwin" and not where:      # macos takes the real one, whatever HOME says
            where = [x for x in [os.path.expanduser("~/.Trash/" + tr)] if os.path.exists(x)]
            for x in where: os.remove(x)
        check("and is still there", len(where) == 1, where)

    f = send("up.bin", big, id="PC-1", dir=work)
    check("upload into a folder", until(lambda: read(work + "/up.bin") == big), (f, info(f)))
    check("no notice for that", not os.path.exists(tmp + "/notices") and os.listdir(down) == [])
    check("teachers may not choose a folder, and do not see it", send("t.txt", b"t", ck=kru, id="PC-1", dir=work)[0] == 403 and call(kru, "/files")[1]["files"] == [])
    check("a folder that is none", send("t.txt", b"t", id="PC-1", dir=work + "/no")[0] == 502)
    check("a link is not taken for the folder", send("t.txt", b"t", id="PC-1", dir=work + "/link")[0] == 502 and "changed" in why(fs("mkdir", work + "/link", name="x")))
    # the student puts a link where the folder was after it was listed
    other = os.path.join(tmp, "other"); put(other + "/keep.txt", b"keep"); os.makedirs(work + "/swap"); put(work + "/swap/keep.txt", b"mine"); shutil.rmtree(work + "/swap"); os.symlink(other, work + "/swap")
    for op, k in (("delete", {"paths": [work + "/swap/keep.txt"]}), ("move", {"paths": [work + "/swap/keep.txt"], "to": work}), ("rename", {"path": work + "/swap/keep.txt", "name": "z"})): fs(op, k.pop("path", ""), **k)
    check("a swapped folder is noticed", read(other + "/keep.txt") == b"keep" and os.listdir(other) == ["keep.txt"])

    hlp = starth()
    check("the helper offers it", until(lambda: machine().get("hfs") is True, 15), open(tmp + "/hlog").read())
    r = fs("list", full=True); check("full rights: no recycle bin", r[0] == 200 and r[1].get("trash") is False, r)
    check("full rights: look, download", "up.bin" in names(work, full=True) and get(work + "/up.bin", full=True) == big)
    ext = os.path.join(tmp, "tree"); put(ext + "/x/y.txt"); os.symlink(other, ext + "/x/l")
    r = fs("delete", paths=[ext], full=True); check("full rights: delete for good, not what links point to", r[1].get("done") == 1 and not os.path.exists(ext) and read(other + "/keep.txt") == b"keep", r)
    f = send("admin.bin", big, id="PC-1", dir=work, full=True); check("full rights: upload", until(lambda: read(work + "/admin.bin") == big), info(f))
    check("IT staff cannot upload with full rights and do not see it", send("s.txt", b"s", ck=it, id="PC-1", dir=work, full=True)[0] == 403 and all(not x["full"] for x in call(it, "/files")[1]["files"]))
    f = send("plain.txt", b"plain"); check("ordinary files still go to the downloads folder", until(lambda: read(down + "/plain.txt") == b"plain"), info(f))

    ag.terminate(); ag.wait(10); check("offline is said", until(lambda: fs("list", work)[0] == 409)); check("the helper still works", fs("list", work, full=True)[0] == 200)
    ag = start("--no-control"); check("--no-control refuses", until(lambda: why(fs("list", work)) == "no-control", 15), fs("list", work))
    ag.terminate(); ag.wait(10)
    log = audit()
    check("audit log", all(x in log for x in ("files: opened on PC-1", "files: download of", 'renamed to "b.txt"', "files: deleted", "with full rights", "files: copied", "files: moved", "files: new folder")), log[-1500:])
    check("looking into a folder is not logged each time", log.count("files: opened") <= 8)
finally:
    for p in (ag, hlp):
        if p and p.poll() is None: p.terminate(); p.wait(10)
    srv.send_signal(signal.SIGINT)
    try: srv.wait(10)
    except subprocess.TimeoutExpired: srv.kill()
    if bad: print(open(os.path.join(tmp, "alog"), errors="replace").read()[-1500:])
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
