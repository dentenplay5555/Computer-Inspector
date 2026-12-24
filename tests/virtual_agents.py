#!/usr/bin/env python3
"""Virtual agents for testing Computer Inspector without real student PCs.

Each virtual agent opens its own WebSocket to the server (like a real agent), says what it
can do ("head") and sends a metrics message every second, in the same JSON format as
agent/main.cpp. It answers the dashboard like a real one: made-up screens, messages, the
lock, polls, assignments, files, programs, blocked programs, focus mode, shutdown and restart (it is
back after 20 s). It only pretends: nothing on this computer is opened, locked or saved.
What needs a real computer is refused: full resolution, control, the file manager, updates.

When a feature adds something to "head" in agent/main.cpp, add it to Pc.head() here too,
or the dashboard calls the virtual agents an older version.

Ids follow the seat-map example: A-01..A-06, B-01..B-06, ... (6 per row), so
layout.example.json works out of the box.

With --mix (the default) a few agents behave differently so every state shows up:
  A-02  warning:  CPU around 85 %
  A-03  critical: RAM around 93 %
  A-04  offline:  stops sending after --offline-after seconds
  A-05  jump:     download jumps to ~2000 KB/s after --jump-after seconds
                  (the history branch flags it once learning is over)
  B-01  raises a hand, and B-02 writes, once students may write to the teacher
  LAB-X not in the seat map (only with --mix)
Everyone else sends normal noise. Use --all-normal to turn the special cases off.

Only the Python standard library is used. Ctrl+C stops all agents.
"""
import argparse, colorsys, fnmatch, hashlib, json, os, random, select, struct, sys, time

# tls with the pin, the websocket client and signing in are shared with baseline_test.py
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import Agent, KeyStore, Refused, pin_from_args, join_key_from_args, BUILD

# ---------- the made-up screen ----------
W, H = 80, 45                       # blocks of 8x8 pixels: 640x360

def jpeg(px):
    """A JPEG whose 8x8 blocks each have one colour: px is W*H (r, g, b)."""
    seg = lambda m, d: bytes([0xFF, m]) + struct.pack(">H", len(d) + 2) + d
    out = [b"\xff\xd8", seg(0xDB, bytes([0] + [8] * 64)),
           seg(0xC0, struct.pack(">BHHB", 8, H * 8, W * 8, 3) + bytes([1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0])),
           seg(0xC4, bytes([0x00, 0, 0, 0, 10] + [0] * 12 + list(range(10)))),    # dc: 4 bits for each size
           seg(0xC4, bytes([0x10, 1] + [0] * 15 + [0])),                          # ac: only "nothing more"
           seg(0xDA, bytes([3, 1, 0, 2, 0, 3, 0, 0, 63, 0]))]
    last, bits = [0, 0, 0], []
    for r, g, b in px:
        y = .299 * r + .587 * g + .114 * b
        for c, v in enumerate((y - 128, (b - y) * .564, (r - y) * .713)):
            v = max(-128, min(127, round(v)))
            d, last[c] = v - last[c], v
            n = abs(d).bit_length()
            bits.append(f"{n:04b}" + (f"{d if d > 0 else d + (1 << n) - 1:0{n}b}" if n else "") + "0")
    b = "".join(bits)
    b += "1" * (-len(b) % 8)
    return b"".join(out) + int(b, 2).to_bytes(len(b) // 8, "big").replace(b"\xff", b"\xff\0") + b"\xff\xd9"

def screen(hue, wins, step, locked):
    """A desktop with a taskbar, a window for each open program and a line that moves."""
    col = lambda l, s: tuple(int(255 * v) for v in colorsys.hls_to_rgb(hue, l, s))
    px = [(18, 24, 26) if locked else col(.3 + .3 * (i // W) / H, .45) for i in range(W * H)]
    def box(x, y, w, h, c):
        for j in range(max(0, y), min(H, y + h)):
            for i in range(max(0, x), min(W, x + w)): px[j * W + i] = c
    if locked:                      # a padlock
        box(35, 14, 10, 8, (150, 160, 165)); box(37, 16, 6, 6, (18, 24, 26)); box(32, 21, 16, 12, (90, 200, 180))
        return jpeg(px)
    for k in range(wins):
        x, y = 6 + 13 * k, 4 + 6 * k
        box(x, y, 38, 24, (245, 246, 247)); box(x, y, 38, 2, col(.25, .5))
        for l in range(4): box(x + 2, y + 5 + 4 * l, 30 - 5 * l, 1, (170, 176, 180))
        if k == wins - 1: box(x + 2, y + 21, 1 + step % 34, 1, col(.4, .8))
    box(0, H - 3, W, 3, (28, 32, 36))
    for k in range(wins + 1): box(1 + 4 * k, H - 2, 2, 1, (230, 230, 230) if k else col(.6, .8))
    return jpeg(px)

# ---------- one virtual pc ----------
STUDENTS = ["มะลิ ใจดี", "สมชาย รักเรียน", "Nok Srisuk", "Anan Chaiyo", "ปิติ มานะ"]
PROGRAMS = {"windows": ["chrome", "winword", "excel", "powerpnt", "notepad", "mspaint"],
            "linux": ["firefox", "libreoffice", "gedit", "gimp", "krita", "nautilus"]}

class Pc(Agent):
    def __init__(self, *a, osname, seed, role):
        super().__init__(*a)
        self.os, self.role, self.rnd = osname, role, random.Random(seed)
        self.hue = self.rnd.random(); self.num, self.born = int(self.hue * 1000), time.time()
        self.open = self.rnd.sample(PROGRAMS[osname], 2)
        self.locked, self.words, self.block = False, "", []
        self.web = {"why": "", "on": False, "guard": False, "has": True}    # set up for the website filter
        self.away = 0                       # shut down: until then (inf: for good)
        self.offline()

    def offline(self):
        """What ends with the connection."""
        self.live, self.seq, self.shown, self.voted, self.chatted, self.n, self.todo = False, 0, None, "", False, 0, []
        self.given, self.giving = set(), {}         # assignments seen; files on their way, by the request

    def put(self, m):
        self.ws.send(json.dumps(m))

    def connect(self):
        self.offline()
        super().connect()
        self.head()
        return self

    def head(self):
        """Like send_head in agent/main.cpp."""
        self.put({"type": "head", "id": self.aid, "os": self.os, "cpu_model": "Virtual CPU", "core": 4, "ram_tot_mb": 8192,
                  "thumb": True, "remote": False, "input": False, "draw": False,
                  "locked": self.locked, **({"lock_text": self.words} if self.locked else {}),
                  "block": True, "focus": "", "fs": True, "files": True, "desk": True, "poll": True, "work": True, "shot": True, "topo": True, "periph": True, "show": False, "autostart": True, "look": True, "ai": True,
                  "build": {"sha": hashlib.sha256(b"virtual agent").hexdigest(), "os": self.os, "arch": "x64", "why": "a virtual agent"},
                  **({"web_setup": self.web} if self.os == "windows" else {})})

    def later(self, s, f):
        self.todo.append((time.time() + s, f))

    def tick(self):
        """Answers that take a student or a computer some time."""
        now = time.time()
        due, self.todo = [f for t, f in self.todo if t <= now], [x for x in self.todo if x[0] > now]
        for f in due: f()

    def picture(self, fresh):
        what = (tuple(self.open), int(time.time()) if self.live else int(time.time()) // 10, self.locked)
        if what == self.shown and not fresh: return
        self.shown = what
        jpg = screen(self.hue, len(self.open), what[1], self.locked)
        self.ws.send_bin(struct.pack(">BHHH", 0xA1, W * 8, H * 8, self.seq & 0xFFFF) + jpg)   # stream_proto.hpp
        self.seq += 1

    def ask(self, m):
        self.n += 1
        self.put({"n": self.n, **m})

    def health(self):
        h = {"up": int(time.time() - self.born) + 3600 * (self.num % 200), "temp": 45 + self.num % 50}
        if self.num % 2: h["bat"] = {"per": 20 + self.num % 80, "plug": self.num % 3 == 0, "health": 50 + self.num % 50, "cycles": 10 + self.num}
        return h

    def look(self, what):
        """What agent/look.hpp answers."""
        r, now = self.rnd, int(time.time() * 1000)
        if what == "procs":
            return [{"pid": 1000 + i, "name": p + (".exe" if self.os == "windows" else ""), "path": f"/apps/{p}", "start": now - r.randrange(60, 9000) * 1000, "cpu": round(r.uniform(0, 20), 1),
                     "ram": round(r.uniform(20, 900), 1), "conns": r.randrange(5), "rx": round(r.uniform(0, 300), 1), "tx": round(r.uniform(0, 30), 1), "hung": i == 2 and self.num % 4 == 0}
                    for i, p in enumerate([*self.open, "explorer", "updater", "antivirus"])]
        if what == "ai":                         # tokens by day and model, like agent/aiuse.cpp; some use none
            day = lambda k: time.strftime("%Y-%m-%d", time.localtime(now / 1000 - k * 86400)); use = random.Random(self.num)
            tools = {} if self.num % 3 else {"claude": {"days": {day(k): {"claude-sonnet-5-6": [use.randint(5, 60), use.randint(2000, 60000), use.randint(1000, 40000), use.randint(10**5, 10**6), use.randint(0, 10**5)]} for k in range(1, 20)}}}
            return {"ai": True, "who": "student", "tools": tools}
        if what == "topo":                       # three rooms: two by cable, one on two wi-fi points
            n = self.num; room = n // 8 % 3; net = f"192.168.{room + 1}."; gw = f"02:aa:00:00:00:0{room}"; ap = f"02:bb:00:00:00:0{n % 2}"
            return {"topo": True, "ip": f"{net}{50 + n % 150}", "len": 24, "gw": net + "1", "gwmac": gw, "gwok": True, "mac": f"02:00:00:00:{n // 256:02x}:{n % 256:02x}", "dns": [net + "2"],
                    **({"kind": "wifi", "ap": ap, "ssid": "School"} if room == 2 else {"kind": "cable", "mbps": 100 if n == 3 else 1000}),
                    "seen": [[net + "1", gw], [net + "2", f"02:cc:00:00:00:0{room}"], [net + "9", f"02:dd:00:00:00:0{room}"]]}
        if what == "net":
            bad = self.num % 5 == 0
            ping = lambda to, host, ms, got: {"to": to, "host": host, "sent": 10, "got": got, **({"ms": ms, "jitter": round(ms / 8, 1)} if got else {})}
            return {"gateway": "192.168.1.1", "dns": {"ok": not bad, "name": "example.com", "ms": 14.2}, "ifs": [{"name": "Ethernet", "up": True, "kind": "cable", "ip": "192.168.1.50", "mbps": 1000}, {"name": "Wi-Fi", "up": False, "kind": "wifi", "ip": ""}],
                    "pings": [ping("gateway", "192.168.1.1", .6, 10), ping("server", "192.168.1.13", .9, 9 if bad else 10), ping("internet", "1.1.1.1", 11.5, 0 if bad else 10)]}
        soft = [("Google Chrome", "145.0", "Google LLC"), ("LibreOffice 26.2", "26.2.4", "The Document Foundation"), ("Mozilla Firefox (x64 th)", "162.0", "Mozilla"), ("Python 3.14", "3.14.2", "Python Software Foundation"), ("GIMP 3.0", "3.0.8", "The GIMP Team")]
        return {"hw": {"maker": "Virtual", "model": f"PC {self.num % 3 + 1}", "serial": f"V{self.num:05}", "cpu": "Virtual CPU", "cores": 4, "ram": 8192, "gpu": "Virtual GPU", "os": self.os, "bios": "1.0",
                       "disks": [{"name": "Virtual disk", "size": 256060514304}], "macs": ["Ethernet 02:00:00:00:00:01"]},
                "sw": [{"name": n, "ver": v, "by": b} for i, (n, v, b) in enumerate(soft) if (self.num + i) % 3]}

    def close_blocked(self):
        for p in [p for p in self.open if any(fnmatch.fnmatch(p, b) for b in self.block)]:
            self.open.remove(p)
            self.put({"type": "blocked", "app": p, "why": ""})

    def _handle(self, m):
        t = m.get("type")
        if t == "thumb": self.picture(m.get("fresh") is True)
        elif t == "stream": self.live = m.get("on") is True
        elif t == "block":
            self.block = [x.lower().removesuffix(".exe") for x in m["apps"]]
            self.close_blocked()
        elif t == "desk": self.desk(m)
        elif t == "ask_ack" and m["n"] in self.giving:       # the server takes the file: here it is
            data = self.giving.pop(m["n"])
            if m.get("ok"): self.ws.send_bin(b"S" + struct.pack(">Q", 0) + m["f"].encode() + struct.pack(">Q", 0) + data)
        elif t == "shot":
            self.later(self.rnd.uniform(.1, .6), lambda: self.ws.send_bin(b"P" + struct.pack(">Q", m["n"]) + screen(self.hue, len(self.open), int(time.time()), self.locked)))
        elif t == "files":
            for f in m["list"]:
                self.later(self.rnd.uniform(1, 4), lambda f=f: self.put({"type": "file_done", "f": f["f"], "ok": True, "why": "", "name": f["name"]}))
        elif t == "look": self.later(self.rnd.uniform(.1, .5), lambda: self.put({"type": "look_ack", "n": m["n"], "ok": True, "data": self.look(m.get("what"))}))
        elif t == "autostart": self.put({"type": "autostart", "on": m.get("on") is True, "why": ""})
        elif t == "web_setup":
            self.web.update(on=True, guard=True)
            self.later(self.rnd.uniform(2, 5), lambda: self.put({"type": "web_setup_done", "ok": True, **self.web}))
        elif t == "fs": self.put({"type": "fs_ack", "n": m["n"], "ok": False, "why": "a virtual agent has no files"})
        elif t == "periph": self.put({"type": "periph_state", "mic": m.get("mic") is True, "why": ""})
        elif t == "control" and m.get("action") in ("sound", "sound_set"):
            self.sound = {**getattr(self, "sound", {"outs": [{"id": "a", "name": "Speakers", "def": True}, {"id": "b", "name": "Projector", "def": False}], "vol": 40, "mute": False, "mics": 1}), **{k: v for k, v in json.loads(m.get("text") or "{}").items() if k != "out"}}
            self.put({"type": "control_ack", "n": m["n"], "ok": True, "programs": [self.sound]})
        elif t == "control": self.control(m)
        else: super()._handle(m)

    def desk(self, m):
        p = m.get("poll")
        if p and p["open"] and p["mine"] < 0 and p["id"] != self.voted:
            self.voted = p["id"]
            self.later(self.rnd.uniform(2, 15), lambda: self.ask({"type": "vote", "p": p["id"], "i": self.rnd.randrange(len(p["opts"]))}))
        for w in m.get("works") or []:
            if w["id"] in self.given: continue
            self.given.add(w["id"])
            if not w["files"] and self.rnd.random() < .75: self.later(self.rnd.uniform(2, 20), lambda w=w: self.hand_in(w))
        if m.get("chat") and not self.chatted:
            self.chatted = True
            if self.role == "hand" and not m.get("hand"): self.later(3, lambda: self.ask({"type": "hand", "on": True, "text": "เครื่องพิมพ์ไม่ทำงาน / The printer does not work"}))
            if self.role == "write" and not m.get("msgs"): self.later(5, lambda: self.ask({"type": "ask", "text": "ขออนุญาตสอบถามเรื่องการบ้านค่ะ / May I ask about the homework?"}))

    def hand_in(self, w):
        who, data = self.rnd.choice(STUDENTS), f"{w['title']}\n{self.aid}\n".encode() * self.rnd.randint(1, 4000)
        self.giving[self.n + 1] = data
        self.ask({"type": "hand_in", "w": w["id"], "student": who, "name": self.rnd.choice(["report.docx", "งาน.pdf", "answers.txt"]), "size": len(data)})

    def control(self, m):
        a, text, why, more, end = m.get("action"), m.get("text", ""), "", {}, None
        name = text.lower().removesuffix(".exe")
        if a == "programs": more = {"programs": [{"name": p, "desc": p.capitalize()} for p in self.open]}
        elif a == "installed": more = {"programs": [{"name": p.capitalize(), "key": p} for p in PROGRAMS[self.os]]}
        elif a == "app_check": more = {"programs": [{"name": text}] if name in self.open else []}
        elif a == "bookmark":
            b = json.loads(m.get("text") or "{}")
            if b.get("kind") == "app" and b["what"].lower() not in PROGRAMS[self.os]: why = "not installed"
            more = {"programs": [{"name": b["what"], "say": "pretend: " + b["what"] if b.get("kind") == "cmd" else "", "waits": False, "code": 0}]}
        elif a == "launch":
            if name not in self.open: self.open.append(name)
            more = {"programs": [{"name": name.capitalize(), "waits": False}]}
        elif a in ("quit", "quit_force"):
            if name in self.open: self.open.remove(name)
        elif a in ("lock_on", "lock_off"):
            self.locked, self.words = a == "lock_on", text
            if self.locked: more = {"text": True}
        elif a in ("shutdown", "reboot"): end = a
        elif a != "message": why = "unknown action"
        self.put({"type": "control_ack", "n": m["n"], "ok": not why, **({"why": why} if why else {}), **more})
        if a == "launch": self.close_blocked()
        if end:
            self.put({"type": "event", "kind": "restart" if end == "reboot" else "off", "what": ""})
            self.away = time.time() + 20 if end == "reboot" else float("inf")
            print(f"  {self.aid}: {'restarting, back in 20 s' if end == 'reboot' else 'shut down'}")

def seat_ids(n):
    out = []
    for i in range(n):
        row, col = divmod(i, 6)
        out.append(f"{chr(ord('A') + row // 26 - 1) if row > 25 else ''}{chr(ord('A') + row % 26)}-{col + 1:02d}")
    return out

def main():
    ap = argparse.ArgumentParser(description="Start virtual agents that send test metrics.")
    ap.add_argument("-n", "--count", type=int, default=12, help="number of agents (default 12)")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--pin", help="the server's agent pin (default: read build/server.crt)")
    ap.add_argument("--pin-file", help="server.crt to take the pin from")
    ap.add_argument("--join-key", help="the server's join key (default: read build/agents.json)")
    ap.add_argument("--join-key-file", help="agents.json to take the join key from")
    ap.add_argument("--key-file", default=os.path.join(BUILD, "virtual_agents.keys.json"),
                    help="where the virtual pcs keep their own keys")
    ap.add_argument("--all-normal", action="store_true", help="no warning/critical/offline/jump agents")
    ap.add_argument("--offline-after", type=int, default=20, help="seconds before A-04 goes quiet")
    ap.add_argument("--jump-after", type=int, default=120, help="seconds before A-05 download jumps")
    ap.add_argument("--seconds", type=int, default=0, help="stop after this many seconds (0 = until Ctrl+C)")
    ap.add_argument("--seed", type=int, default=None)
    a = ap.parse_args()
    pin = pin_from_args(a.pin, a.pin_file)
    store = KeyStore(a.key_file, pin)
    join_key = join_key_from_args(a.join_key, a.join_key_file)
    if not 1 <= a.count <= 600:
        sys.exit("--count must be between 1 and 600")
    rnd = random.Random(a.seed)

    ids = seat_ids(a.count)
    role = {i: "normal" for i in ids}
    if not a.all_normal:
        for mid, r in (("A-02", "warn"), ("A-03", "crit"), ("A-04", "offline"), ("A-05", "jump"), ("B-01", "hand"), ("B-02", "write")):
            if mid in role:
                role[mid] = r
        ids.append("LAB-X")
        role["LAB-X"] = "normal"
    os_of = {mid: ("windows" if k % 3 else "linux") for k, mid in enumerate(ids)}

    print(f"Virtual agents -> wss://{a.host}:{a.port}/agent (pin {pin})")
    specials = {mid: r for mid, r in role.items() if r != "normal"}
    print(f"  {len(ids)} agents: {', '.join(ids)}")
    if specials:
        desc = {"warn": "CPU ~85 % (warning)", "crit": "RAM ~93 % (critical)",
                "offline": f"stops after {a.offline_after} s (offline 30 s later)",
                "jump": f"download jumps to ~2000 KB/s after {a.jump_after} s",
                "hand": "raises a hand once students may write", "write": "writes to the teacher once students may"}
        for mid, r in specials.items():
            print(f"  {mid}: {desc[r]}")
    print("Ctrl+C to stop.")

    pcs = {mid: Pc(a.host, a.port, pin, mid, store, join_key, osname=os_of[mid], seed=rnd.random(), role=role[mid]) for mid in ids}
    conns = {}
    warned = False
    start = time.time()
    sec = 0
    try:
        while not a.seconds or sec < a.seconds:
            for mid in ids:
                r = role[mid]
                if time.time() < pcs[mid].away:
                    if mid in conns:
                        conns.pop(mid).close()
                    continue
                if pcs[mid].away:                      # after a restart everything is as new
                    pcs[mid].away, pcs[mid].locked = 0, False
                if r == "offline" and sec >= a.offline_after:
                    if mid in conns:
                        conns.pop(mid).close()
                    continue
                cpu = min(100, max(0, rnd.gauss(25, 6)))
                ram = min(100, max(0, rnd.gauss(45, 4)))
                rx = max(0, rnd.gauss(80, 25))
                tx = max(0, rnd.gauss(20, 8))
                if r == "warn":
                    cpu = min(100, max(0, rnd.gauss(85, 2)))
                if r == "crit":
                    ram = min(100, max(0, rnd.gauss(93, 1)))
                if r == "jump" and sec >= a.jump_after:
                    rx = max(0, rnd.gauss(2000, 150))
                total_mb = 8192
                msg = {"type": "metrics", "id": mid, "os": os_of[mid], "ts": int(time.time() * 1000),
                       "cpu": round(cpu, 1),
                       "ram": {"used_mb": int(total_mb * ram / 100), "total_mb": total_mb, "per": round(ram, 1)},
                       "net": {"rx_kbps": round(rx, 1), "tx_kbps": round(tx, 1)},
                       "disk": {"use_gb": 120.0, "tot_gb": 256.0, "per": 46.9}, "health": pcs[mid].health()}
                try:
                    if mid not in conns:
                        conns[mid] = pcs[mid].connect()
                    conns[mid].send(msg)
                    if conns[mid].live:
                        conns[mid].picture(False)
                    warned = False
                except Refused as e:
                    sys.exit(str(e))
                except (OSError, ValueError):
                    # server not up yet or restarted: retry next second
                    old = conns.pop(mid, None)
                    if old:
                        old.close()
                    if not warned:
                        print(f"Cannot reach the server at {a.host}:{a.port}, retrying every second...")
                        warned = True
            sec += 1
            # the rest of the second belongs to the dashboard: answer at once
            while (left := start + sec - time.time()) > 0:
                by = {c.ws.s: mid for mid, c in conns.items()}
                got = select.select(list(by), [], [], min(left, .2))[0] if by else time.sleep(min(left, .2)) or []
                for s, mid in by.items():
                    try:
                        if s in got:
                            conns[mid].poll()
                        conns[mid].tick()
                    except (OSError, ValueError):
                        conns.pop(mid).close()         # it connects again in the next second
    except KeyboardInterrupt:
        pass
    for s in conns.values():
        s.close()
    print(f"\nStopped after {sec} s.")

if __name__ == "__main__":
    main()
