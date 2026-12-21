#!/usr/bin/env python3
"""Tests the website filter on a copy of build/server in a temporary folder.

Needs ports 53, 80, 443, 8080 and 8081 free (CI_PORT=8280: 8280 and 8281 for the last two), the internet, and the right to open port 53
(macOS: nothing special; Linux: run it as root).
Only the Python standard library is used.
"""
import http.client, json, os, shutil, socket, ssl, struct, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import BUILD, TLS
PORT = int(os.environ.get("CI_PORT", 8080))
for port in (PORT, PORT + 1):
    with socket.socket() as k:
        if k.connect_ex(("127.0.0.1", port)) == 0: sys.exit(f"port {port} is in use: a server is running already")

bad = 0
def check(what, ok, more=""):
    global bad
    bad += not ok
    print(("ok    " if ok else "WRONG ") + what + (f"  [{more}]" if more != "" and not ok else ""), flush=True)

def query(name, kind=1, qid=0x1234):
    return struct.pack(">HHHHHH", qid, 0x0100, 1, 0, 0, 0) + b"".join(bytes([len(p)]) + p.encode() for p in name.split(".")) + b"\0" + struct.pack(">HH", kind, 1)

def parse(r):
    """(id, rcode, [A addresses]) of an answer"""
    qid, fl, _, an = struct.unpack(">HHHH", r[:8])
    i = 12
    while r[i]: i += r[i] + 1
    i += 5
    out = []
    for _ in range(an):
        while r[i] and r[i] < 0xC0: i += r[i] + 1
        i += 2 if r[i] >= 0xC0 else 1
        t, _, ttl, n = struct.unpack(">HHIH", r[i:i + 10])
        i += 10
        if t == 1: out.append(socket.inet_ntoa(r[i:i + 4]))
        i += n
    return qid, fl & 15, out

def udp(host, q, timeout=6):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(timeout)
    try:
        s.sendto(q, (host, 53)); return s.recv(65535)
    except OSError: return None
    finally: s.close()

def tcp(host, q):
    with socket.create_connection((host, 53), 6) as s:
        s.sendall(struct.pack(">H", len(q)) + q)
        b = b""
        while len(b) < 2 or len(b) < 2 + struct.unpack(">H", b[:2])[0]:
            c = s.recv(65535)
            if not c: return None
            b += c
        return b[2:]

tmp = tempfile.mkdtemp(prefix="ci-web-")
exe = os.path.join(tmp, "server"); shutil.copy(os.path.join(BUILD, "server"), exe)
subprocess.run([exe, "--set-password"], input="test-password\ntest-password\n", text=True, stdout=subprocess.DEVNULL, check=True)
srv = None
cookie = ""
def start():
    global srv, cookie
    srv = subprocess.Popen([exe, "--port", str(PORT), "--http-port", str(PORT + 1)], stdout=open(os.path.join(tmp, "log"), "a"), stderr=subprocess.STDOUT)
    for _ in range(50):
        time.sleep(.2)
        try:
            r, h = call("/login", {"password": "test-password"}); cookie = h.get("Set-Cookie", "").split(";")[0]; return
        except OSError: pass
    raise SystemExit("the server did not start:\n" + open(os.path.join(tmp, "log")).read())
def call(path, body=None):
    c = http.client.HTTPSConnection("127.0.0.1", PORT + 1, context=TLS, timeout=8)
    c.request("POST" if body is not None else "GET", path, None if body is None else json.dumps(body), {"Content-Type": "application/json", "Cookie": cookie})
    r = c.getresponse(); d = r.read(); c.close()
    return (r.status, json.loads(d) if d else None), dict(r.getheaders())
def api(path, body=None): return call(path, body)[0]

try:
    start()
    me = api("/snapshot")[1].get("web") or (time.sleep(2) or api("/snapshot")[1]["web"])
    LAN = me["ip"]
    check("off by default", not me["on"] and not me["running"] and udp("127.0.0.1", query("example.com"), 1) is None)
    st, j = api("/webfilter", {"on": True, "dns": ""})
    check("turned on", st == 200 and j["web"]["running"], j)
    check("has a real dns server", bool(j["web"]["up"]), j)
    for who, f in (("udp", udp), ("tcp", tcp)):
        r = f("127.0.0.1", query("example.com")); p = parse(r) if r else None
        check(f"{who}: other names are passed on", bool(p) and p[0] == 0x1234 and p[1] == 0 and p[2], p)
    r = udp("127.0.0.1", query("no-such-name.invalid")); check("a name that does not exist stays that way", r and parse(r)[1] == 3)
    check("own address is refused as real dns", api("/webfilter", {"on": True, "dns": LAN})[0] == 400)
    check("text is refused as real dns", api("/webfilter", {"on": True, "dns": "dns.google"})[0] == 400)

    for site, why in (("com", "site wide"), ("co.th", "site wide"), ("you tube", "site wide"), ("a..b", "bad site"), ("1.2.3.4", "bad site"), ("ไทย.com", "bad site")):
        st, j = api("/blocklist", {"id": "", "name": "x", "kind": "all", "target": "", "apps": [], "sites": [site]})
        check(f"not a website: {site}", st == 400 and j["error"] == why, j)
    st, j = api("/blocklist", {"id": "", "name": "web", "kind": "all", "target": "", "apps": [], "sites": ["https://www.YouTube.com/watch?v=1", "example.com."]})
    check("a list with websites only", st == 200 and j["sites"] == ["youtube.com", "example.com"], j)
    L = {"id": j["id"], "name": "web", "kind": "all", "target": "", "apps": [], "sites": j["sites"]}
    # this computer is the server's own: "all" leaves it out
    check("the server's own computer is left out", parse(udp("127.0.0.1", query("example.com")))[2] != [LAN])

    # computers on other addresses cannot be played from here: the rest goes by a list for this one
    from ciproto import Agent, KeyStore
    with open(os.path.join(tmp, "agents.json")) as f: join = json.load(f)["join_key"]
    with open(os.path.join(tmp, "server.crt")) as f:
        from ciproto import pin_of_der
        pin = pin_of_der(ssl.PEM_cert_to_DER_cert(f.read()))
    a = Agent(LAN, PORT, pin, "WEB-1", KeyStore(os.path.join(tmp, "keys.json"), pin), join).connect()
    told = []
    def live():
        while srv and srv.poll() is None:
            try:
                a.ws.send(json.dumps({"type": "metrics", "cpu": 5, "ram": {"per": 5}, "net": {"tx_kbps": 1, "rx_kbps": 1}, "disk": {"per": 5}, "os": "Test"}))
                end = time.time() + 1
                while time.time() < end:
                    m = a.ws.recv(.2)
                    if m and ("youtube.com" in m or "example.com" in m): told.append(m)
            except OSError: return
    threading.Thread(target=live, daemon=True).start(); time.sleep(2.5)
    check("a list for one computer", api("/blocklist", {**L, "kind": "pc", "target": "WEB-1"})[0] == 200)
    for n in ("youtube.com", "www.youtube.com", "M.YouTube.COM", "example.com"):
        p = parse(udp(LAN, query(n))); check(f"blocked: {n}", p[1:] == (0, [LAN]), p)
    p = parse(tcp(LAN, query("youtube.com"))); check("blocked over tcp", p[2] == [LAN], p)
    for k in (28, 65): p = parse(udp(LAN, query("youtube.com", k))); check(f"blocked, type {k}: empty", p[1:] == (0, []), p)
    p = parse(udp(LAN, query("notyoutube.com"))); check("notyoutube.com is not blocked", p[2] != [LAN], p)
    p = parse(udp(LAN, query("python.org"))); check("python.org is not blocked", p[1] == 0 and p[2] and p[2] != [LAN], p)
    check("firefox's sign that names are filtered", parse(udp(LAN, query("use-application-dns.net")))[1] == 3)
    def guard():
        g = http.client.HTTPSConnection(LAN, PORT + 1, context=TLS, timeout=5); g.request("GET", "/weblist"); r = g.getresponse(); return r.status, json.loads(r.read())
    check("the guard's list, without a login", guard() == (200, {"sites": ["example.com", "youtube.com"]}), guard())
    c = http.client.HTTPConnection(LAN, 80, timeout=3); c.request("GET", "/", headers={"Host": "example.com"}); r = c.getresponse()
    check("the page", r.status == 403 and "restricted by your teacher" in r.read().decode())
    t = time.time()
    try: ssl.create_default_context().wrap_socket(socket.create_connection((LAN, 443), 3), server_hostname="youtube.com"); ok = False
    except OSError: ok = True
    check("https is closed at once", ok and time.time() - t < 1, time.time() - t)
    time.sleep(3)
    m = next(x for x in api("/snapshot")[1]["machines"] if x["id"] == "WEB-1")
    check("the card says so", m["hit"] and m["hit"]["site"] and m["web"], m)
    check("the student is told once, about both", len(told) == 1 and "youtube.com" in told[0] and "example.com" in told[0], told)
    log = open(os.path.join(tmp, "audit.log")).read()
    check("audit.log: one line for each website", log.count("website blocked on WEB-1: youtube.com") == 1, log)
    check("audit.log: nothing about other websites", "python.org" not in log)

    for junk in (b"", b"x", b"\0" * 12, query("youtube.com")[:-3], b"\x12\x34\x01\0\0\1\0\0\0\0\0\0" + b"\x3f" * 40, b"\x12\x34\x81\x80\0\1" + b"\0" * 30, os.urandom(400), query("a" * 63 + ".com")[:20]):
        udp(LAN, junk, .05)
    slow = [socket.create_connection((LAN, 53), 2) for _ in range(40)]
    r = udp(LAN, query("python.org")); check("still answers after junk and 40 idle connections", r and parse(r)[2])
    for s in slow: s.close()
    got = []
    ts = [threading.Thread(target=lambda i=i: got.append(udp(LAN, query("python.org", qid=i)) )) for i in range(200)]
    for x in ts: x.start()
    for x in ts: x.join()
    good = [g for g in got if g and parse(g)[2]]
    check("200 lookups at once", len(good) > 190 and len({parse(g)[0] for g in good}) == len(good), len(good))

    api("/webfilter", {"on": True, "dns": "192.0.2.1"}); t = time.time(); r = udp(LAN, query("python.org"))
    check("the real dns is gone: says so", r and parse(r)[1] == 2 and time.time() - t < 6, r)
    check("and blocked ones stay blocked", parse(udp(LAN, query("youtube.com")))[2] == [LAN])
    api("/webfilter", {"on": True, "dns": "1.1.1.1"}); check("another real dns", parse(udp(LAN, query("python.org")))[2] != [])
    api("/blocklist", {**L, "kind": "pc", "target": "WEB-1", "on": False}); check("list off: opens again", parse(udp(LAN, query("youtube.com")))[2] != [LAN])
    api("/blocklist", {**L, "kind": "pc", "target": "WEB-1", "on": True}); time.sleep(1)

    # focus mode: only its websites open
    f = api("/focus", {"id": "", "name": "Exam", "kind": "pc", "target": "WEB-1", "apps": [], "sites": ["python.org", "youtube.com"], "mins": 5})[1]["id"]
    n0 = len(told); api("/focus/run", {"id": f, "on": True, "mins": 5}); at = lambda n: parse(udp(LAN, query(n)))[2]
    check("focus: its websites open", at("python.org") not in ([], [LAN]) and at("www.python.org") != [LAN])
    check("focus: others do not", [at(n) for n in ("wikipedia.org", "www.google.com", "notpython.org")] == [[LAN]] * 3)
    check("focus: a blocked one stays blocked", at("youtube.com") == [LAN])
    check("focus: what windows looks up to find the internet", at("www.msftconnecttest.com") != [LAN])
    check("focus: the guard's list", guard() == (200, {"sites": ["example.com", "youtube.com"], "only": ["python.org"]}), guard())
    with open(os.path.join(tmp, "audit.log"), encoding="utf-8") as h: check("focus: nothing about each name", "wikipedia" not in h.read())
    api("/focus/run", {"id": f, "on": False}); check("focus over: opens again", at("wikipedia.org") != [LAN] and "only" not in guard()[1])

    api("/webfilter", {"on": False, "dns": "1.1.1.1"}); check("filter off: the guard's list is empty", guard() == (200, {"sites": []}), guard())
    api("/webfilter", {"on": True, "dns": "1.1.1.1"})
    srv.send_signal(2); srv.wait(15); check("stops", srv.returncode == 0, srv.returncode)
    start(); time.sleep(1)
    w = api("/snapshot")[1]
    check("after a restart: on, same dns", (w.get("web") or {}).get("running") and w["web"]["dns"] == "1.1.1.1", w.get("web"))
    check("after a restart: blocked although the agent is gone", parse(udp(LAN, query("youtube.com")))[2] == [LAN])
    api("/webfilter", {"on": False, "dns": ""}); check("off", udp(LAN, query("example.com"), 1) is None)
    # port 53 in use
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("0.0.0.0", 53))
    j = api("/webfilter", {"on": True, "dns": ""})[1]; check("port 53 in use is said", not j["web"]["running"] and j["web"]["err"] == "port 53", j); s.close()
finally:
    if srv and srv.poll() is None: srv.send_signal(2); srv.wait(15)
    shutil.rmtree(tmp, ignore_errors=True)
print("all good" if not bad else f"{bad} wrong")
sys.exit(bool(bad))
