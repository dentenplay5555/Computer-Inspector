"""What the newer tests share: a copy of build/server in a folder of its own, made-up computers and the
real helper. Ports: CI_PORT and the next one (8080 and 8081). `--hold` (Lab.hold) keeps it running and shows the
dashboard, logged in, at http://127.0.0.1:8199/ for a look; only this computer can reach that."""
import http.client, http.server, json, os, shutil, signal, socket, ssl, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS, WS, Agent, KeyStore, pin_from_args, join_key_from_args
def until(f, s=10):
    end = time.time() + s
    while time.time() < end:
        if f(): return True
        time.sleep(.1)
    return False
class PC:                                    # reports like the real agent
    def __init__(self, lab, i, os_="linux", head=None, **metrics):
        self.i, self.os, self.on, self.lock, self.more, self.got = i, os_, True, threading.Lock(), metrics, []
        self.a = Agent("127.0.0.1", lab.port, lab.pin, i, KeyStore(os.path.join(lab.tmp, "key-" + i), lab.pin), lab.join).connect()
        self.send({"type": "head", "cpu_model": "test", "core": 4, "ram_tot_mb": 8000, **(head or {})})
        for f in (self.run, self.read): threading.Thread(target=f, daemon=True).start()
    def send(self, m):
        with self.lock: self.a.ws.send(json.dumps(m))
    def report(self): self.send({"type": "metrics", "id": self.i, "ts": int(time.time() * 1000), "os": self.os, "cpu": self.more.get("cpu", 5), "ram": {"per": self.more.get("ram", 20), "total_mb": 8000, "used_mb": 1600}, "disk": {"per": self.more.get("disk", 10)}, "net": {"rx_kbps": 1, "tx_kbps": 1}})
    def run(self):
        while self.on:
            try: self.report()
            except OSError: return
            time.sleep(1)
    def read(self):
        while self.on:
            try: m = self.a.ws.recv(1)
            except TimeoutError: continue
            except (OSError, ValueError): return
            if m and isinstance(m, str): self.got.append(json.loads(m))
    def stop(self): self.on = False; self.a.close()
class Lab:
    def __init__(self, name, args=(), env=None, files=None):
        self.port = int(os.environ.get("CI_PORT", 8080)); self.http = self.port + 1; self.bad = 0; self.procs = []; self.pcs = {}; self.args, self.env = list(args), {**os.environ, **(env or {})}
        for p in (self.port, self.http):
            with socket.socket() as k:
                if k.connect_ex(("127.0.0.1", p)) == 0: sys.exit(f"port {p} is in use: a server is running already")
        self.tmp = os.path.realpath(tempfile.mkdtemp(prefix=f"ci-{name}-")); ext = ".exe" if os.name == "nt" else ""
        self.exe = os.path.join(self.tmp, "server" + ext); shutil.copy(os.path.join(BUILD, "server" + ext), self.exe)
        d = os.path.join(BUILD, "..", "dashboard")
        os.symlink(d, os.path.join(self.tmp, "dashboard")) if "--hold" in sys.argv else shutil.copytree(d, os.path.join(self.tmp, "dashboard"))
        for k, v in (files or {}).items(): open(os.path.join(self.tmp, k), "w", encoding="utf8").write(v if isinstance(v, str) else json.dumps(v))
        subprocess.run([self.exe, "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
        self.start(); self.admin = self.login("admin", "test-password")
        self.pin, self.join = pin_from_args(None, self.tmp + "/server.crt"), join_key_from_args(None, self.tmp + "/agents.json")
    def start(self):
        self.srv = subprocess.Popen([self.exe, "--port", str(self.port), "--http-port", str(self.http), *self.args], cwd=self.tmp, env=self.env, stdout=open(self.tmp + "/log", "a"), stderr=subprocess.STDOUT)
        if not until(lambda: socket.socket().connect_ex(("127.0.0.1", self.http)) == 0, 20): sys.exit(open(self.tmp + "/log").read())
    def restart(self): self.srv.send_signal(signal.SIGINT); self.srv.wait(15); self.start()
    def check(self, what, ok, more=""):
        self.bad += not ok; print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
    def call(self, path, body=None, ck=None, headers=None):
        c = http.client.HTTPSConnection("127.0.0.1", self.http, context=TLS, timeout=60)
        c.request("POST" if body is not None else "GET", path, json.dumps(body) if body is not None else None, {"Content-Type": "application/json", "Cookie": self.admin if ck is None else ck, **(headers or {})})
        r = c.getresponse(); d = r.read(); c.close(); self.head, self.raw = dict(r.getheaders()), d
        try: return r.status, json.loads(d) if d else None
        except ValueError: return r.status, None
    def login(self, name, pw): self.call("/login", {"name": name, "password": pw}, ck=""); return self.head.get("Set-Cookie", "").split(";")[0]
    def user(self, name, role): self.call("/users/add", {"name": name, "role": role, "password": "test-password-2", "mine": "test-password"}); return self.login(name, "test-password-2")
    def pc(self, i, **k): self.pcs[i] = PC(self, i, **k); until(lambda: self.machine(i)); return self.pcs[i]
    def snap(self): return self.call("/snapshot")[1]
    def machine(self, i): return next((m for m in self.snap()["machines"] if m["id"] == i), None)
    def audit(self): return open(self.tmp + "/audit.log", encoding="utf8").read()
    def log(self): return open(self.tmp + "/log", encoding="utf8", errors="replace").read()
    def helper(self, i, env=None):
        open(self.tmp + f"/{i}.join", "w").write(self.join)
        p = subprocess.Popen([os.path.join(BUILD, "helper"), "--port", str(self.port), "--pin", self.pin, "--id", i, "--key-file", self.tmp + f"/{i}.hkey", "--join-file", self.tmp + f"/{i}.join"], env={**os.environ, **(env or {})}, stdin=subprocess.DEVNULL, stdout=open(self.tmp + "/hlog", "a"), stderr=subprocess.STDOUT)
        self.procs.append(p); return p
    def hold(self, minutes=20):
        # passes bytes on, and puts the login and the right origin into each request
        def serve(c):
            try:
                s = ssl.create_default_context(); s.check_hostname = False; s.verify_mode = ssl.CERT_NONE
                head = b""
                while b"\r\n\r\n" not in head:
                    d = c.recv(65536)
                    if not d: return
                    head += d
                h, body = head.split(b"\r\n\r\n", 1); up = b"upgrade: websocket" in h.lower()
                out = [x for x in h.split(b"\r\n") if x.split(b":")[0].lower() not in ((b"host", b"origin", b"cookie", b"referer") if up else (b"host", b"origin", b"cookie", b"referer", b"connection"))]
                out += [f"Host: 127.0.0.1:{self.http}".encode(), f"Origin: https://127.0.0.1:{self.http}".encode(), b"Cookie: " + self.admin.encode()] + ([] if up else [b"Connection: close"])
                u = s.wrap_socket(socket.create_connection(("127.0.0.1", self.http)), server_hostname="x"); u.sendall(b"\r\n".join(out) + b"\r\n\r\n" + body)
                def pump(a, b):
                    try:
                        while d := a.recv(65536): b.sendall(d)
                    except OSError: pass
                    for x in (a, b):
                        try: x.shutdown(socket.SHUT_RDWR)
                        except OSError: pass
                threading.Thread(target=pump, args=(c, u), daemon=True).start(); pump(u, c)
            except OSError: pass
            finally: c.close()
        l = socket.create_server(("127.0.0.1", 8199)); l.settimeout(1); end = time.time() + minutes * 60; stop = []
        signal.signal(signal.SIGTERM, lambda *a: stop.append(1)); print("ready", flush=True)
        while time.time() < end and not stop:
            try: threading.Thread(target=serve, args=(l.accept()[0],), daemon=True).start()
            except TimeoutError: pass
    def end(self):
        e = sys.exc_info()
        if e[0] and e[0] is not SystemExit: import traceback; traceback.print_exc(); self.bad += 1; print(self.log()[-600:])
        for p in self.pcs.values(): p.stop()
        for p in self.procs + [self.srv]:
            if p.poll() is None: p.terminate()
        for p in self.procs + [self.srv]:
            try: p.wait(10)
            except subprocess.TimeoutExpired: p.kill()
        shutil.rmtree(self.tmp, ignore_errors=True); print(f"{self.bad} wrong" if self.bad else "all good"); sys.exit(bool(self.bad))
