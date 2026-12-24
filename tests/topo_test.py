#!/usr/bin/env python3
"""Tests the network map: a copy of build/server with made-up agents, on Linux also the real build/agent, which only reports what
this computer knows already. macOS and Linux. Needs ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281). About 50 s:
the server waits before it says that computers went away together.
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
tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-topo-")); exe = tmp + "/server"; shutil.copy(BUILD + "/server", exe); os.symlink(os.path.join(BUILD, "..", "dashboard"), tmp + "/dashboard")
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
def serve(): return subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(HTTP)], cwd=tmp, stdout=open(tmp + "/log", "a"), stderr=subprocess.STDOUT)
srv, real, ck = serve(), None, ""
def call(path, body=None):
    global ck
    c = http.client.HTTPSConnection("127.0.0.1", HTTP, context=TLS, timeout=30)
    c.request("GET" if body is None else "POST", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": ck})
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
login = lambda: until(lambda: call("/login", {"password": "test-password", "name": "admin"})[0] == 200)
class PC:
    def __init__(self, i, place):
        self.i, self.place, self.on, self.asked = i, place, True, 0
        self.a = Agent("127.0.0.1", PORT, me["pin"], i, KeyStore(f"{tmp}/{i}", me["pin"]), me["join_key"]).connect()
        self.send({"type": "head", "id": i, "os": "windows", "core": 4, "ram_tot_mb": 8192, "topo": True}); threading.Thread(target=self.run, daemon=True).start()
    def send(self, m): self.a.ws.send(json.dumps(m))
    def run(self):
        at = 0
        while self.on:
            try:
                if time.time() - at > 1: at = time.time(); self.send({"type": "metrics", "id": self.i, "ts": int(at * 1000), "os": "windows", "cpu": 5, "ram": {"per": 20, "total_mb": 8000, "used_mb": 1600}, "disk": {"per": 10}, "net": {"rx_kbps": 1, "tx_kbps": 1}})
                t = self.a.ws.recv(.05); m = json.loads(t) if t else {}
            except TimeoutError: continue
            except Exception: return
            if m.get("type") == "look" and m.get("what") == "topo": self.asked += 1; self.send({"type": "look_ack", "n": m["n"], "ok": True, "data": self.place})
    def end(self): self.on = False; time.sleep(.1); self.a.close()
GW = "02:aa:00:00:00:0"
def place(net, n, gw, **x): return {"topo": True, "ip": f"192.168.{net}.{n}", "len": 24, "gw": f"192.168.{net}.1", "gwmac": GW + gw, "gwok": True, "mac": f"2:0:0:0:{gw}:{n:x}", "kind": "cable", "mbps": 1000, "dns": [f"192.168.{net}.1"], "seen": [[f"192.168.{net}.1", GW + gw]], **x}
seg = lambda gw: next(s for s in call("/network")[1]["segs"] if s["gwmac"] == GW + gw)
risk = lambda gw, k: next((r for r in seg(gw)["risks"] if r["k"] == k), None)
L = []
try:
    check("the server starts", login()); me = call("/me")[1]
    A = [PC(f"A-{n}", place(1, n + 10, "1", **({"mbps": 100} if n == 0 else {}), seen=[["192.168.1.1", GW + "1"], ["192.168.1.9", "02:cc:00:00:00:01" if n else "02:cc:00:00:00:02"], ["192.168.1.255", "ff:ff:ff:ff:ff:ff"], ["10.9.9.9", "02:cc:00:00:00:09"], ["192.168.1.11", "02:00:00:00:01:0b"]])) for n in range(4)]
    B = [PC(f"B-{n}", place(1, n + 10, "2", kind="wifi", ap="02-BB-00-00-00-01", ssid="School", dns=["192.168.1.2"] if n else ["192.168.1.2", "fd00::1"])) for n in range(3)]     # the same addresses behind another gateway
    odd = PC("ODD", {"topo": True, "gw": ""}); L += [*A, *B, odd]
    check("everyone is asked", until(lambda: all(p.asked for p in L), 6)); check("two networks with the same addresses", until(lambda: len(seg("1")["pcs"]) == 4 and len(seg("2")["pcs"]) == 3) and seg("1")["net"] == "192.168.1.0/24")
    check("a computer without a network", call("/network")[1]["none"] == ["ODD"])
    d = seg("1")["devs"]; check("other devices: no broadcast, other networks or own computers", sorted((x["ip"], x["mac"], x["by"]) for x in d) == [("192.168.1.9", "02:cc:00:00:00:01", 3), ("192.168.1.9", "02:cc:00:00:00:02", 1)], d)
    check("one address, two devices", len(risk("1", "clash")["macs"]) == 2 and risk("2", "clash") is None); check("a slow cable", risk("1", "slow")["pcs"] == ["A-0"], risk("1", "slow"))
    check("what they share", risk("1", "gw")["n"] == 4 and risk("2", "ap") == {"k": "ap", "ap": "02:bb:00:00:00:01", "n": 3} and risk("2", "dns")["n"] == 2 and risk("1", "dns") is None and risk("1", "lost") is None)
    check("the wi-fi point", seg("2")["aps"] == [{"mac": "02:bb:00:00:00:01", "ssid": "School", "name": "", "n": 3}], seg("2")["aps"])
    check("names", call("/network/name", {"mac": "02:CC:00:00:00:01", "name": "Printer"})[0] == 200 and seg("1")["devs"][0]["name"] == "Printer" and call("/network/name", {"mac": "nonsense", "name": "x"})[0] == 400)
    for p in A: p.place = {**p.place, "gwok": False, "gwmac": ""}
    n = A[1].asked; check("asked again", call("/network/ask", {})[1]["n"] == 8 and until(lambda: all(p.asked > n for p in A)))
    check("no answer from the gateway", until(lambda: any(r["k"] == "gwdown" and r["n"] == 4 for s in call("/network")[1]["segs"] for r in s["risks"])))
    for p in A: p.place = {**p.place, "gwok": True, "gwmac": GW + "1"}
    call("/network/ask", {}); until(lambda: len(seg("1")["pcs"]) == 4)
    real = subprocess.Popen([BUILD + "/agent", "--host", "127.0.0.1", "--port", str(PORT), "--id", "REAL", "--pin", me["pin"], "--join-key", me["join_key"], "--no-view", "--no-autostart"], cwd=tmp, env={**{k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS")}, "HOME": tmp}, stdout=open(tmp + "/alog", "w"), stderr=subprocess.STDOUT) if sys.platform.startswith("linux") else None
    for p in B: p.end()
    check("a network that is gone is noticed", until(lambda: risk("2", "lost") is not None, 45), open(tmp + "/log").read()[-300:]); r = risk("2", "lost")
    check("how many, and that others were left", r and (r["times"], r["alone"], r["n"], r["of"]) == (1, 1, 3, 3) and risk("1", "lost") is None and risk("2", "aplost")["times"] == 1, r)
    off = lambda: next(p for p in seg("2")["pcs"] if p["id"] == "B-1"); x = off()
    check("administrators see the last addresses of computers that are off", not x["on"] and (x["ip"], x["mac"]) == ("192.168.1.11", "02:00:00:00:02:0b"), x); check("not needed while it is on", all("mac" not in p for p in seg("1")["pcs"] if p["on"]))
    call("/users/add", {"name": "it", "role": "staff", "password": "test-password-2", "mine": "test-password"}); call("/login", {"password": "test-password-2", "name": "it"})
    x = off(); check("IT staff do not", not x["on"] and "ip" not in x and "mac" not in x, x); login()
    ev = json.dumps(call("/timeline")[1]); check("and in the timeline", "lost the connection within" in ev and ("all on the Wi-Fi point 02:bb" in ev or "behind the gateway 192.168.1.1" in ev), ev[:400])
    if real: check("the real agent", until(lambda: any(p["id"] == "REAL" for s in call("/network")[1]["segs"] for p in s["pcs"]) or "REAL" in call("/network")[1]["none"]))
    for p in A + [odd]: p.on = False
    srv.terminate(); srv.wait(); srv = serve(); login(); L += [PC(p.i, p.place) for p in A] + [PC("B-0", B[0].place)]; until(lambda: len(seg("1")["pcs"]) == 4 and seg("2"))
    check("kept over a restart", len(seg("1")["pcs"]) == 4 and seg("1")["devs"][0]["name"] == "Printer" and risk("2", "lost")["times"] == 1)
finally:
    if real: real.terminate(); real.wait()
    for x in L: x.on = False
    srv.terminate(); srv.wait(); shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
