#!/usr/bin/env python3
"""Tests software installation: a copy of build/server, made-up helpers and the real one (on Linux as root in a
namespace of its own it installs with a made-up pacman; elsewhere it must refuse). Needs ports 8080 and 8081 free
(CI_PORT=8280: 8280 and 8281). Only the Python standard library is used.
"""
import hashlib, http.client, json, os, shutil, socket, struct, subprocess, sys, tempfile, threading, time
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
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-sw-"))
ext = ".exe" if os.name == "nt" else ""
exe = os.path.join(tmp, "server" + ext); shutil.copy(os.path.join(BUILD, "server" + ext), exe)
shutil.copytree(os.path.join(BUILD, "..", "dashboard"), os.path.join(tmp, "dashboard"))
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
srv = serve()
def call(ck, path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("POST" if body is not None else "GET", path, json.dumps(body) if body is not None else None, {"Content-Type": "application/json", "Cookie": ck})
    r = c.getresponse(); d = r.read(); c.close(); call.head = dict(r.getheaders())
    try: return r.status, json.loads(d) if d else None
    except ValueError: return r.status, None
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.1)
    return False
def login():
    until(lambda: socket.socket().connect_ex(("127.0.0.1", HTTP)) == 0)
    call("", "/login", {"password": "test-password", "name": "admin"}); return call.head.get("Set-Cookie", "").split(";")[0]
def raw(ck, path, data, **h):
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("POST", path, data, {"Content-Type": "application/octet-stream", "Cookie": ck, **{k.replace("_", "-"): str(v) for k, v in h.items()}})
    r = c.getresponse(); d = json.loads(r.read()); c.close(); return r.status, d
class PC:                                    # an agent (numbers) and its helper (orders)
    def __init__(self, i, os_="windows", helper=True):
        self.i, self.os, self.on, self.orders, self.got, self.auto = i, os_, True, [], b"", True
        self.a = Agent("127.0.0.1", PORT, pin, i, KeyStore(os.path.join(tmp, i), pin), join).connect(); self.h = None
        threading.Thread(target=self.run, daemon=True).start()
        if helper: self.up()
    def up(self):
        self.h = Agent("127.0.0.1", PORT, pin, self.i, KeyStore(os.path.join(tmp, self.i + "-h"), pin), join, role="helper").connect()
        self.h.ws.binary = True
        self.h.ws.send(json.dumps({"type": "can", "files": True, "services": True, "install": True, "build": {"sha": "0", "os": self.os, "arch": "x86_64", "why": ""}}))
        threading.Thread(target=self.read, args=(self.h,), daemon=True).start()
    def run(self):
        while self.on:
            try: self.a.ws.send(json.dumps({"type": "metrics", "id": self.i, "ts": int(time.time() * 1000), "os": self.os, "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}}))
            except OSError: return
            time.sleep(1)
    def done(self, o, why="", note=""): self.h.ws.send(json.dumps({"type": "sw_done", "job": o["job"], "ok": not why, "why": why, "note": note}))
    def read(self, h):
        while self.on and self.h is h:
            try: m = h.ws.recv(1)
            except TimeoutError: continue
            except OSError: return
            if isinstance(m, bytes):
                if m[:1] != b"I": continue
                assert int.from_bytes(m[1:9], "big") == len(self.got); self.got += m[9:]; o = self.orders[-1]
                if len(self.got) < o["size"]: h.ws.send(json.dumps({"type": "sw_get", "job": o["job"], "at": len(self.got)}))
                else: self.done(o, "" if hashlib.sha256(self.got).hexdigest() == o["sha"] else "damaged")
                continue
            m = json.loads(m or "{}")
            if m.get("type") != "sw": continue
            self.orders.append(m)
            if m["kind"] == "file": self.got = b""; h.ws.send(json.dumps({"type": "sw_get", "job": m["job"], "at": 0}))
            elif self.auto: self.done(m)
    def down(self): h, self.h = self.h, None; h.close()
    def stop(self):
        self.on = False; self.a.close()
        if self.h: self.h.close()
def snap(): return call(adm, "/snapshot")[1]
def err(path, body, c=None): r = call(c or adm, path, body); return r[0] if r[0] == 200 else r[1].get("error")
def sw(): return call(adm, "/software")[1]
def job(i): return next(j for j in sw()["jobs"] if j["id"] == i)
def st(i): return {k: p["st"] for k, p in job(i)["pcs"].items()}
def run(**b): r = call(adm, "/software/run", b); return r[1].get("id") or r[1].get("error")
P, real = {}, None
W = {"mine": "test-password"}
try:
    adm = login(); pin, join = pin_from_args(None, tmp + "/server.crt"), join_key_from_args(None, tmp + "/agents.json")
    P = {"PC-1": PC("PC-1"), "PC-2": PC("PC-2"), "PC-3": PC("PC-3", "linux"), "PC-4": PC("PC-4", helper=False)}
    check("who can do it", until(lambda: len(snap()["machines"]) == 4 and {m["id"] for m in snap()["machines"] if m["sw"]} == {"PC-1", "PC-2", "PC-3"}), snap()["machines"])
    call(adm, "/group", {"id": "", "name": "2/1", "ids": ["PC-1", "PC-3"]}); until(lambda: snap()["groups"]); gid = snap()["groups"][0]["id"]
    # ---- the list
    check("the password is needed", [err("/software/item", {"name": "x", "kind": "pkg", "win": "a.b", "mine": m}) for m in ("", "no")] == ["wrong", "wrong"] and sw()["items"] == [])
    check("wrong ones", [err("/software/item", {**W, **x}) for x in ({"name": "", "kind": "pkg", "win": "a.b"}, {"name": "x", "kind": "zip"}, {"name": "x", "kind": "pkg"}, {"name": "x", "kind": "pkg", "win": "a b"}, {"name": "x", "kind": "pkg", "lin": "-Syu"}, {"name": "x", "kind": "pkg", "win": 'a"&calc'}, {"name": "x", "kind": "file"}, {"id": "p9", "name": "x", "kind": "pkg", "win": "a.b"})] == ["no name", "bad kind", "no package", "bad package", "bad package", "bad package", "no file", "unknown"])
    vlc = call(adm, "/software/item", {**W, "name": "VLC", "kind": "pkg", "win": "VideoLAN.VLC", "lin": "vlc", "match": "VLC media player"})[1]["id"]
    seven = call(adm, "/software/item", {**W, "name": "7-Zip", "kind": "pkg", "win": "7zip.7zip"})[1]["id"]
    blob = os.urandom(5 * 1024 * 1024 + 11)
    def upload(name, d):
        f = call(adm, "/software/new", {"name": name, "size": len(d)})[1]
        if "f" not in f: return f["error"]
        for at in range(0, len(d), 4 * 1024 * 1024): r = raw(adm, "/software/data", d[at:at + 4 * 1024 * 1024], X_File=f["f"], X_At=at)
        assert r[1]["ready"]; return f["f"]
    check("only installers", upload("a.txt", b"x") == "bad file" and upload("a.sh", b"x") == "bad file")
    r = call(adm, "/software/item", {**W, "name": "Own", "kind": "file", "f": upload("../own setup.exe", blob), "args": "/S"}); own = r[1].get("id")
    i = next(x for x in sw()["items"] if x["id"] == own)
    check("an installer", (i["file"], i["os"], i["size"], i["sha"]) == ("own setup.exe", "windows", len(blob), hashlib.sha256(blob).hexdigest()) and os.listdir(tmp + "/software") == [i["sha"]], i)
    check("changed without a new file", call(adm, "/software/item", {**W, "id": own, "name": "Own 2", "kind": "file", "args": "/quiet"})[0] == 200 and next(x for x in sw()["items"] if x["id"] == own)["sha"] == i["sha"])
    # ---- orders
    check("wrong orders", [run(**x) for x in ({"op": "x"}, {"op": "install"}, {"op": "install", "item": "p9", "all": True}, {"op": "remove", "item": own, "all": True}, {"op": "install", "item": vlc, "group": "g9"}, {"op": "install", "item": vlc, "ids": ["PC-9"]}, {"op": "install", "item": vlc, "all": True, "date": "2020-01-01", "time": "10:00"}, {"op": "install", "item": vlc, "all": True, "date": "x"})] == ['needs "op"', 'needs "item"', "unknown", "by name", "unknown group", "unknown id", "past", "bad time"])
    a = run(op="install", item=vlc, group=gid)
    check("each system gets its own name", until(lambda: st(a) == {"PC-1": 2, "PC-3": 2}) and P["PC-1"].orders[-1]["what"] == "VideoLAN.VLC" and P["PC-3"].orders[-1]["what"] == "vlc" and not P["PC-2"].orders, job(a))
    a = run(op="install", item=own, all=True)
    check("a file arrives whole", until(lambda: st(a)["PC-1"] == st(a)["PC-2"] == 2, 15) and P["PC-1"].got == P["PC-2"].got == blob and P["PC-1"].orders[-1]["args"] == "/quiet", st(a))
    check("not on another system, and one waits for its helper", st(a)["PC-3"] == 3 and job(a)["pcs"]["PC-3"]["why"] == "other system" and st(a)["PC-4"] == 0, job(a))
    check("cancelled", err("/software/cancel", {"id": a}) == 200 and st(a)["PC-4"] == 4 and err("/software/cancel", {"id": a}) == "unknown")
    for x in P.values(): x.auto = False; x.orders.clear()
    a, b = run(op="install", item=seven, ids=["PC-1"]), run(op="remove", name="Old Program", ids=["PC-1"])
    check("one after the other", until(lambda: st(a)["PC-1"] == 1) and not time.sleep(2) and st(b)["PC-1"] == 0 and len(P["PC-1"].orders) == 1)
    P["PC-1"].down(); time.sleep(.5); P["PC-1"].up()
    check("asked again after a lost connection", until(lambda: len(P["PC-1"].orders) == 2) and P["PC-1"].orders[1]["job"] == a, P["PC-1"].orders)
    srv.terminate(); srv.wait(); srv = serve(); adm = login()
    for x in list(P.values()): x.stop()
    P = {"PC-1": PC("PC-1"), "PC-2": PC("PC-2"), "PC-3": PC("PC-3", "linux")}; P["PC-1"].auto = False
    check("and after a restart of the server", until(lambda: P["PC-1"].orders) and P["PC-1"].orders[0]["job"] == a, P["PC-1"].orders)
    P["PC-1"].done({"job": a}, "it ended with code 5")
    check("why it did not work", until(lambda: st(a)["PC-1"] == 3) and job(a)["pcs"]["PC-1"]["why"] == "it ended with code 5")
    check("then the next one, by its name", until(lambda: len(P["PC-1"].orders) == 2) and [P["PC-1"].orders[1][k] for k in ("op", "kind", "what")] == ["remove", "name", "Old Program"], P["PC-1"].orders)
    P["PC-1"].done({"job": b}, "", "restart"); check("with a note", until(lambda: job(b)["pcs"]["PC-1"]["note"] == "restart"))
    P["PC-2"].done({"job": b}); check("nobody answers for another one", st(b) == {"PC-1": 2})
    s = snap()["clock"]; at = time.strftime("%Y-%m-%d %H:%M", time.localtime(time.time() + 86400)).split()
    a = run(op="install", item=seven, ids=["PC-2"], date=at[0], time=at[1]); time.sleep(2)
    check("a later one waits", st(a) == {"PC-2": 0} and abs(job(a)["at"] / 1000 - time.time() - 86400) < 61 and not P["PC-2"].orders)
    check("a program leaves the list, its file too", err("/software/delete", {"id": own}) == 200 and os.listdir(tmp + "/software") == [])
    # ---- the real helper
    root = sys.platform == "linux" and os.geteuid() == 0; hd = os.path.join(tmp, "hdir"); os.makedirs(hd); hx = os.path.join(hd, "helper"); shutil.copy(os.path.join(BUILD, "helper"), hx)
    if root:
        open(tmp + "/pacman", "w").write(f'#!/bin/sh\necho "$@" >> {tmp}/calls\nfor a; do case $a in /*) cp "$a" {tmp}/came;; esac; done\n[ "$3" = broken ] && {{ echo "error: target not found: broken"; exit 1; }}\n[ "$4" = slow ] && sleep 3\nexit 0\n'); os.chmod(tmp + "/pacman", 0o755)
        subprocess.run(["mount", "--bind", tmp + "/pacman", "/usr/bin/pacman"], check=True)
    open(hd + "/helper.join", "w").write(join)
    real = subprocess.Popen([hx, "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "REAL"], cwd=hd, stdin=subprocess.DEVNULL, stdout=open(tmp + "/hlog", "a"), stderr=subprocess.STDOUT)
    ra = PC("REAL", "linux", helper=False); P["REAL"] = ra
    check("the real helper can", until(lambda: any(m["id"] == "REAL" and m["sw"] for m in snap()["machines"]), 15), snap()["machines"])
    if root:
        a = run(op="install", item=vlc, ids=["REAL"]); check("installs a package", until(lambda: st(a) == {"REAL": 2}) and open(tmp + "/calls").read() == "-S --noconfirm --needed vlc\n", job(a))
        f = call(adm, "/software/item", {**W, "name": "Own", "kind": "file", "f": upload("own.pkg.tar.zst", blob)})[1]["id"]
        a = run(op="install", item=f, ids=["REAL"]); check("installs a file", until(lambda: st(a) == {"REAL": 2}, 15) and open(tmp + "/came", "rb").read() == blob and not os.path.exists(hd + "/software"), job(a))
        call(adm, "/software/item", {**W, "id": seven, "name": "Slow", "kind": "pkg", "lin": "slow"})
        a = run(op="install", item=seven, ids=["REAL"]); until(lambda: st(a) == {"REAL": 1}); time.sleep(1); real.terminate(); real.wait()
        real = subprocess.Popen([hx, "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin, "--id", "REAL"], cwd=hd, stdin=subprocess.DEVNULL, stdout=open(tmp + "/hlog", "a"), stderr=subprocess.STDOUT)
        check("a new helper does it again", until(lambda: st(a) == {"REAL": 2}, 20) and open(tmp + "/calls").read().count("slow") == 2, job(a))
        a = run(op="remove", name="broken", ids=["REAL"]); check("says why not", until(lambda: st(a) == {"REAL": 3}) and job(a)["pcs"]["REAL"]["why"] == "error: target not found: broken", job(a))
        a = run(op="remove", name="-Syu", ids=["REAL"]); check("never an option", until(lambda: st(a) == {"REAL": 3}) and job(a)["pcs"]["REAL"]["why"] == "not a package name", job(a))
    else:
        a = run(op="remove", name="vlc", ids=["REAL"]); check("without full rights it refuses", until(lambda: st(a) == {"REAL": 3}) and job(a)["pcs"]["REAL"]["why"] == "the helper has no full rights", job(a))
    log = open(os.path.join(tmp, "audit.log"), encoding="utf8").read()
    miss = [x for x in ('software "VLC" saved: winget VideoLAN.VLC package vlc', "software to install: VLC on ", "software installed: VLC on PC-1", "installing did not work: it ended with code 5", "software cancelled: Own 2", 'software "Own 2" deleted') if x not in log]
    check("all of it is in the log", not miss, miss)
finally:
    for p in P.values(): p.stop()
    if real: real.terminate(); real.wait()
    srv.terminate(); srv.wait()
    if bad: print(open(os.path.join(tmp, "log"), errors="replace").read()[-1500:], open(tmp + "/hlog").read()[-800:] if os.path.exists(tmp + "/hlog") else "")
    shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong"); sys.exit(bad > 0)
