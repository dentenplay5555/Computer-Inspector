#!/usr/bin/env python3
"""Tests that one bad message does not end the agent or the helper: a made-up server sends the real build/agent and
build/helper hundreds of messages with wrong fields. They have to stay, answer and go on reporting. No message is a
valid command: nothing on this computer is locked, shut down, installed or changed. macOS and Linux. Needs port 8080
free (CI_PORT=8280: that one). AGENT, HELPER: other programs to test. Also measures what an agent sends. About 40 s.
"""
import base64, faulthandler, hashlib, json, os, random, shutil, socket, ssl, struct, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, pin_of_der
faulthandler.dump_traceback_later(100, exit=True)      # never hangs
bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)
PORT = int(os.environ.get("CI_PORT", 8080)); tmp = os.path.realpath(tempfile.mkdtemp(prefix="ci-rob-")); os.makedirs(tmp + "/bin"); os.makedirs(tmp + "/home")
for n in ("osascript", "notify-send", "loginctl", "systemctl", "shutdown", "pactl", "modprobe"): open(f"{tmp}/bin/{n}", "w").write("#!/bin/sh\nexit 1\n"); os.chmod(f"{tmp}/bin/{n}", 0o755)
# a certificate and its pin: those of a server that never gets a visitor
shutil.copy(BUILD + "/server", tmp + "/server"); os.symlink(os.path.join(BUILD, "..", "dashboard"), tmp + "/dashboard")
subprocess.run([tmp + "/server", "--set-password"], input="test-password\ntest-password\n", text=True, capture_output=True)
p = subprocess.Popen([tmp + "/server", "--port", str(PORT), "--http-port", str(PORT + 1)], cwd=tmp, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
end = time.time() + 10
while time.time() < end and not (os.path.exists(tmp + "/server.key") and socket.socket().connect_ex(("127.0.0.1", PORT)) == 0): time.sleep(.1)
p.terminate(); p.wait()
der = ssl.PEM_cert_to_DER_cert(open(tmp + "/server.crt").read())
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(tmp + "/server.crt", tmp + "/server.key")
lst = socket.create_server(("127.0.0.1", PORT))
class Side:                                  # one connection of the made-up server
    def __init__(self):
        self.got, self.on, self.lock = [], True, threading.Lock(); h = b""; end = time.time() + 20
        while b"\r\n\r\n" not in h:            # the first connection only looks at the certificate
            assert time.time() < end, "nobody connects"
            h = b""; lst.settimeout(10); c, _ = lst.accept(); c.settimeout(10)
            try:
                self.c = ctx.wrap_socket(c, server_side=True)
                while b"\r\n\r\n" not in h:
                    x = self.c.recv(4096)
                    if not x: break
                    h += x
            except OSError: h = b""
        self.c.settimeout(None)
        key = next(l.split(b": ")[1] for l in h.split(b"\r\n") if l.lower().startswith(b"sec-websocket-key")).strip()
        self.c.sendall(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + base64.b64encode(hashlib.sha1(key + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest()) + b"\r\n\r\n")
        threading.Thread(target=self.run, daemon=True).start(); self.send({"type": "hello", "nonce": "ab" * 16})
        assert self.wait(lambda m: m.get("type") in ("join", "auth")); self.send({"type": "welcome", "key": "cd" * 32})
    def frame(self, op, b):
        with self.lock: self.c.sendall(bytes([0x80 | op]) + (bytes([len(b)]) if len(b) < 126 else b"\x7e" + struct.pack(">H", len(b)) if len(b) < 65536 else b"\x7f" + struct.pack(">Q", len(b))) + b)
    def send(self, m): self.frame(1, (m if isinstance(m, str) else json.dumps(m)).encode())
    def take(self, n):
        b = b""
        while len(b) < n:
            x = self.c.recv(n - len(b))
            if not x: raise OSError("closed")
            b += x
        return b
    def run(self):
        try:
            part = b""
            while True:
                a, l = self.take(2); l &= 127
                if l == 126: l = struct.unpack(">H", self.take(2))[0]
                elif l == 127: l = struct.unpack(">Q", self.take(8))[0]
                k = self.take(4); d = bytes(x ^ k[i & 3] for i, x in enumerate(self.take(l))); op = a & 15
                if op == 9: self.frame(10, d)
                elif op == 8: break
                elif op in (0, 1):
                    part += d
                    if a & 128:
                        try: m = json.loads(part)
                        except ValueError: m = {}
                        self.got.append((time.time(), len(part), m)); part = b""
        except (OSError, ValueError): pass
        self.on = False
    def wait(self, f, s=10, since=0):
        end = time.time() + s
        while time.time() < end:
            if any(t >= since and f(m) for t, _, m in list(self.got)): return True
            time.sleep(.05)
        return False
rnd = random.Random(7); ODD = [None, True, -1, 1e300, 2 ** 63, [], {}, [None], {"a": 1}, [[1]], "\ud7ff\x01", "x" * 3000]
def storm(s, types, fields, n):
    for i in range(n):
        m = {"type": rnd.choice(types), **{k: rnd.choice(ODD) for k in rnd.sample(fields, rnd.randrange(len(fields) + 1))}}
        if m["type"] == "control" and isinstance(m.get("action"), str): m["action"] = 5
        s.send(m)
        if i % 20 == 0: time.sleep(.02)
    for x in ("", "{", "[]", "5", "null", '{"type":5}', '{"type":null}', '{"type":"control","n":1}', '{"type":"control","n":-1,"action":[]}'): s.send(x)
    for x in (b"", b"F", b"U" * 9, b"I" + b"\xff" * 40, b"F" + b"\0" * 8, bytes(range(256)) * 20): s.frame(2, x)
env = {**{k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "XDG_RUNTIME_DIR")}, "HOME": tmp + "/home", "PATH": tmp + "/bin:" + os.environ["PATH"]}
def start(prog, name, more):
    d = f"{tmp}/{name}"; os.makedirs(d); shutil.copy(prog, d + "/" + name); return subprocess.Popen([d + "/" + name, "--host", "127.0.0.1", "--port", str(PORT), "--pin", pin_of_der(der), *more], cwd=d, env=env, stdout=open(d + "/log", "w"), stderr=subprocess.STDOUT)
ag = hp = None
try:
    ag = start(os.environ.get("AGENT", BUILD + "/agent"), "agent", ["--id", "ROBUST", "--join-key", "AAAA-BBBB-CCCC", "--no-view", "--no-autostart", "--no-control"]); a = Side()
    met = lambda m: m.get("type") == "metrics"
    check("the agent signs in and reports", a.wait(met)); t = time.time(); time.sleep(16)
    v = [(x, n, m) for x, n, m in a.got if met(m) and x >= t + 1]; print(f"      an agent sends {len(v) / 15:.2f} reports a second, {sum(n for _, n, _ in v) / 15:.0f} bytes a second"); check("not every second, and never long without", 3 <= len(v) <= 7, len(v))
    storm(a, ["control", "files", "desk", "block", "focus", "look", "thumb", "stream", "shot", "periph", "poll", "update", "fs", "autostart_", "lock_", "ask_ack", "blocks", "view", "remote", "rekeyed", "nonsense"],
          ["n", "action", "text", "list", "on", "mic", "undo", "apps", "what", "fps", "q", "w", "fresh", "tell", "size", "sha", "op", "path", "rules", "chat", "poll", "work", "url", "t", "f", "ok", "why", "pics", "until", "id"], 700)
    t = time.time(); check("the agent is still there after 700 bad messages", a.wait(met, 12, t) and ag.poll() is None and a.on, open(tmp + "/agent/log").read()[-600:])
    a.send({"type": "look", "n": 77, "what": "nothing"}); check("and answers", a.wait(lambda m: m.get("type") == "look_ack" and m.get("n") == 77, 10, t) or a.wait(lambda m: m.get("why") == "no-control", 1), "")
    ag.terminate(); ag.wait(10); ag = None
    kd = tmp + "/helper"; open(tmp + "/join", "w").write("AAAA-BBBB-CCCC\n"); hp = start(os.environ.get("HELPER", BUILD + "/helper"), "helper", ["--id", "ROBUST", "--join-file", tmp + "/join", "--foreground"]); h = Side()
    check("the helper signs in", h.wait(lambda m: m.get("type") == "can"))
    storm(h, ["files", "sw_", "update", "fs", "term_size", "term_ack", "term_close", "nonsense", "rekey"], ["n", "list", "job", "op", "kind", "what", "file", "sha", "args", "size", "t", "cols", "rows", "path", "agent", "dir"], 500)
    t = time.time(); h.send({"type": "accounts", "t": "x"}); check("the helper is still there and answers", h.wait(lambda m: m.get("type") == "accounts", 10, t) and hp.poll() is None, open(kd + "/log").read()[-600:])
finally:
    for x in (ag, hp):
        if x: x.terminate(); x.wait()
    shutil.rmtree(tmp, ignore_errors=True)
print(f"{bad} wrong" if bad else "all good"); sys.exit(bool(bad))
