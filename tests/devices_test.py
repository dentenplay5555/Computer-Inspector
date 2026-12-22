#!/usr/bin/env python3
"""Tests sound and devices: a copy of build/server with made-up agents and helpers; on Linux also the real build/agent
with a made-up pactl, so that nothing on this computer changes. macOS and Linux. Needs ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281).
"""
import http.client, json, os, shutil, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, Agent, KeyStore
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); HTTP = PORT + 1
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-dev-")); exe = tmp + "/server"; shutil.copy(BUILD + "/server", exe); os.symlink(os.path.join(BUILD, "..", "dashboard"), tmp + "/dashboard")
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(tmp + "/log", "a"), stderr=subprocess.STDOUT)
srv, real, ck = serve(), None, ""
def call(path, body=None, who=None):
    global ck
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("GET" if body is None else "POST", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": who or ck})
    r = c.getresponse(); x = r.read(); s = r.getheader("Set-Cookie"); c.close()
    if s: ck = s.split(";")[0]
    try: return r.status, json.loads(x)
    except ValueError: return r.status, None
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        try:
            if f(): return True
        except (OSError, KeyError, IndexError, TypeError, StopIteration): pass
        time.sleep(.1)
    return False
login = lambda n="admin", p="test-password": until(lambda: call("/login", {"password": p, "name": n})[0] == 200)
class Side:                                  # an agent or a helper; what it was told is in .told
    def __init__(self, i, helper=False, new=True, why=None):
        self.i, self.helper, self.on, self.told, self.why, self.snd = i, helper, True, [], why or {}, {"outs": [{"id": "a", "name": "Speakers", "def": True}, {"id": "b", "name": "HDMI", "def": False}], "vol": 30, "mute": False, "mics": 1}
        self.a = Agent("127.0.0.1", PORT, me["pin"], i, KeyStore(f"{tmp}/{i}{helper}", me["pin"]), me["join_key"], role="helper" if helper else "").connect()
        self.send({"type": "can", "files": True, "services": True, "install": True, "periph": new} if helper else {"type": "head", "id": i, "os": "windows", "core": 4, "ram_tot_mb": 8192, "periph": new})
        threading.Thread(target=self.run, daemon=True).start()
    def send(self, m): self.a.ws.send(json.dumps(m))
    def run(self):
        at = 0
        while self.on:
            try:
                if not self.helper and time.time() - at > 1: at = time.time(); self.send({"type": "metrics", "id": self.i, "ts": int(at * 1000), "os": "windows", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}})
                t = self.a.ws.recv(.05)
                m = json.loads(t) if t else {}
            except TimeoutError: continue
            except Exception: return
            if m.get("type") == "periph":
                self.told.append(m)
                if self.helper: self.send({"type": "periph_state", **{k: {"on": m[k], "why": "" if m[k] else self.why.get(k, "")} for k in ("mic", "cam", "usb")}})
                else: self.send({"type": "periph_state", "mic": m["mic"], "why": self.why.get("mic", "")})
            if m.get("type") == "control":
                x = json.loads(m.get("text") or "{}"); why = "" if x.get("out", "a") in "ab" else "unknown device"
                for k in ("vol", "mute"): self.snd[k] = x.get(k, self.snd[k])
                self.send({"type": "control_ack", "n": m["n"], "ok": not why, "why": why, "programs": [self.snd]})
    def end(self): self.on = False; time.sleep(.1); self.a.close()
dev = lambda i: next(m for m in call("/snapshot")[1]["machines"] if m["id"] == i)["dev"]
L = []
try:
    check("the server starts", login()); me = call("/me")[1]
    a1, h1, a2, a3 = Side("PC-1"), Side("PC-1", True), Side("PC-2"), Side("PC-3", new=False); L += [a1, h1, a2, a3]
    check("computers", until(lambda: len(call("/snapshot")[1]["machines"]) == 3) and dev("PC-1") is None)
    # ---- sound
    s, r = call("/sound", {"id": "PC-1"}); check("what there is", s == 200 and r["sound"]["vol"] == 30 and len(r["sound"]["outs"]) == 2, r)
    r = call("/sound", {"id": "PC-1", "vol": 80, "mute": True})[1]; check("volume and mute", r["sound"]["vol"] == 80 and r["sound"]["mute"] is True)
    r = call("/sound", {"all": True, "vol": 10})[1]; check("all of them", len(r["results"]) == 3 and a1.snd["vol"] == a2.snd["vol"] == 10)
    check("a device that is gone", call("/sound", {"id": "PC-1", "out": "zz"})[1]["results"][0]["why"] == "unknown device")
    check("wrong ones", [call("/sound", x)[0] for x in ({"id": "PC-1", "vol": 101}, {"all": True}, {"all": True, "out": "a"}, {"id": "nope"})] == [400, 400, 400, 404])
    # ---- devices
    check("camera and microphone off", call("/devices", {"id": "PC-1", "cam": False, "mic": False})[0] == 200 and until(lambda: h1.told and h1.told[-1]["cam"] is False and h1.told[-1]["usb"] is True and a1.told[-1]["mic"] is False))
    check("it says so", until(lambda: dev("PC-1") == {"cam": {"why": "", "sure": True}, "mic": {"why": "", "sure": True}}), dev("PC-1"))
    call("/devices", {"all": True, "mic": False}); call("/devices", {"id": "PC-2", "usb": False})
    check("without a helper: what is missing", until(lambda: dev("PC-2") == {"mic": {"why": "", "sure": False}, "usb": {"why": "helper", "sure": True}}), dev("PC-2"))
    check("an old agent", until(lambda: dev("PC-3")["mic"]["why"] == "old"), dev("PC-3"))
    h1.why = {"usb": "no permission"}; call("/devices", {"id": "PC-1", "usb": False}); check("the helper's reason", until(lambda: dev("PC-1")["usb"]["why"] == "no permission"))
    for x in (a1, h1): x.end()
    srv.terminate(); srv.wait(); srv = serve(); login(); a1, h1 = Side("PC-1"), Side("PC-1", True); L += [a1, h1]
    check("the server restarts: it stays off", until(lambda: h1.told[-1]["cam"] is False and h1.told[-1]["usb"] is False and a1.told[-1]["mic"] is False) and until(lambda: dev("PC-1")["cam"]["why"] == ""))
    for x in (a1, h1): x.end()
    call("/devices", {"id": "PC-1", "cam": True, "usb": True, "mic": True}); check("turned on while it is off", until(lambda: dev("PC-1") is None))
    a1, h1 = Side("PC-1"), Side("PC-1", True); L += [a1, h1]
    check("it is told when it is back", until(lambda: h1.told and h1.told[-1]["cam"] is True and a1.told and a1.told[-1]["undo"] is True))
    time.sleep(1); a1.end(); a1 = Side("PC-1"); L.append(a1); time.sleep(1); check("and only once", not a1.told and "PC-1" not in json.load(open(tmp + "/machines.json"))["dev"], a1.told)
    call("/users/add", {"name": "tea", "role": "teacher", "password": "test-pass-1234", "mine": "test-password"}); adm = ck; login("tea", "test-pass-1234")
    check("teachers: not usb storage", call("/devices", {"id": "PC-1", "usb": False})[0] == 403 and call("/devices", {"id": "PC-1", "cam": False})[0] == 200); ck = adm
    # ---- the real agent
    if sys.platform.startswith("linux"):
        os.makedirs(tmp + "/bin"); os.makedirs(tmp + "/home"); st = tmp + "/state"
        json.dump({"def": "s1", "s1": [40, False], "s2": [90, False], "m1": False, "m2": True}, open(st, "w"))
        open(tmp + "/bin/pactl", "w").write(f'''#!{sys.executable}
import json, sys
a = sys.argv[1:]; s = json.load(open("{st}")); say = lambda x: print(json.dumps(x)); vol = lambda v: {{"front-left": {{"value_percent": f"{{v}}%"}}}}
if a[:3] == ["-f", "json", "list"]: say([{{"name": n, "description": "Out " + n, "mute": s[n][1], "volume": vol(s[n][0])}} for n in ("s1", "s2")] if a[3] == "sinks" else [{{"name": "s1.monitor", "mute": False}}] + [{{"name": n, "mute": s[n]}} for n in ("m1", "m2")])
elif a[0] == "get-default-sink": print(s["def"])
elif a[0] == "set-default-sink": s["def"] = a[1]
elif a[0] == "set-sink-volume": s[s["def"]][0] = int(a[2][:-1])
elif a[0] == "set-sink-mute": s[s["def"]][1] = a[2] == "1"
elif a[0] == "set-source-mute": s[a[1]] = a[2] == "1"
if a[0].startswith("set"): json.dump(s, open("{st}", "w"))
'''); os.chmod(tmp + "/bin/pactl", 0o755); os.makedirs(tmp + "/ag"); shutil.copy(BUILD + "/agent", tmp + "/ag/agent")
        real = subprocess.Popen([tmp + "/ag/agent", "--host", "127.0.0.1", "--port", str(PORT), "--id", "REAL", "--pin", me["pin"], "--join-key", me["join_key"], "--no-view", "--no-autostart"], cwd=tmp + "/ag",
            env={**{k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS")}, "HOME": tmp + "/home", "PATH": tmp + "/bin:" + os.environ["PATH"]}, stdout=open(tmp + "/alog", "w"), stderr=subprocess.STDOUT)
        now = lambda: json.load(open(st))
        check("the real agent: what there is", until(lambda: call("/sound", {"id": "REAL"})[1]["sound"] == {"outs": [{"id": "s1", "name": "Out s1", "def": True}, {"id": "s2", "name": "Out s2", "def": False}], "vol": 40, "mute": False, "mics": 2}, 20), call("/sound", {"id": "REAL"}))
        r = call("/sound", {"id": "REAL", "out": "s2", "vol": 25, "mute": True})[1]; check("set there", now()["def"] == "s2" and now()["s2"] == [25, True] and r["sound"]["vol"] == 25, r)
        check("no command in a name", call("/sound", {"id": "REAL", "out": "x'; touch " + tmp + "/evil; '"})[1]["results"][0]["why"] == "unknown device" and not os.path.exists(tmp + "/evil"))
        call("/devices", {"id": "REAL", "mic": False}); check("microphones muted", until(lambda: now()["m1"] is True and now()["m2"] is True) and until(lambda: dev("REAL")["mic"]["why"] == ""))
        x = now(); x["m1"] = False; json.dump(x, open(st, "w")); check("unmuted by the student: muted again", until(lambda: now()["m1"] is True, 6))
        call("/devices", {"id": "REAL", "mic": True}); check("and on again", until(lambda: now()["m1"] is False))
finally:
    if real: real.terminate(); real.wait()
    for x in L: x.on = False
    srv.terminate(); srv.wait(); shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
