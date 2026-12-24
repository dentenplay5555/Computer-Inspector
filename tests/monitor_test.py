#!/usr/bin/env python3
"""Tests the monitoring of services: a copy of build/server, and services of this test's own on this computer.
Nothing outside is asked."""
import http.server, ssl, subprocess, sys, threading, time
from lab import Lab, until
state = {"code": 200, "body": "hello สวัสดี", "wait": 0}
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        time.sleep(state["wait"]); b = state["body"].encode()
        if self.path == "/chunked":
            self.protocol_version = "HTTP/1.1"; self.send_response(200); self.send_header("Transfer-Encoding", "chunked"); self.end_headers(); [self.wfile.write(f"{len(x):x}\r\n".encode() + x + b"\r\n") for x in (b[:3], b[3:])]; self.wfile.write(b"0\r\n\r\n"); return
        self.send_response(state["code"]); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *a): pass
def web(tls=None):
    s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); s.daemon_threads = True
    if tls: c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(*tls); s.socket = c.wrap_socket(s.socket, server_side=True)
    threading.Thread(target=s.serve_forever, daemon=True).start(); return s, s.server_address[1]
now = int(time.time() * 1000); D = 86400000
past = {"old1234567": {"st": 1, "since": now - 9 * D, "why": "", "at": now - 60000, "ms": 40, "raw": [[now - 3600000 + i * 60000, 40 + i % 7] for i in range(60)],
        "half": [[(now // 1800000 - 336 + i) * 1800000, 6 * (40 + i % 30), 6 if i % 97 else 3, 6, 90 + i % 40] for i in range(336)], "day": [[(now // D - 60 + i) * D, 288 * 45, 288 if i % 20 else 270, 288, 200] for i in range(60)],
        "gone": [[now - 20 * D, now - 20 * D + 5400000, "timeout"], [now - 3 * 3600000, now - 3 * 3600000 + 1500000, "refused"]]}}
L = Lab("mon", files={"monitors.json": [{"id": "old1234567", "name": "เว็บโรงเรียน", "kind": "tcp", "target": "127.0.0.1", "port": 1, "every": 3600, "group": "โรงเรียน", "want": "", "server": "", "own": False, "on": False}], "monitors-past.json": past}); check, call = L.check, L.call
def add(ck=None, **k): r = call("/monitor", {"name": k.get("target", "x"), "every": 60, **k}, ck=ck); return r[1].get("mid") if r[0] == 200 else r
def it(i): return next((x for x in call("/monitors")[1]["items"] if x["id"] == i), {})
def fin(i, *st, s=12): return until(lambda: it(i).get("st") in st, s)
try:
    staff, kru = L.user("it", "staff"), L.user("kru", "teacher"); w, port = web(); crt, key = L.tmp + "/t.crt", L.tmp + "/t.key"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", crt, "-days", "2", "-subj", "/CN=localhost"], capture_output=True, check=True); s, sport = web((crt, key))
    u = f"http://127.0.0.1:{port}/"; a = add(kind="web", target=u, want="สวัสดี", group="โรงเรียน"); b = add(kind="tcp", target="127.0.0.1", port=port); c = add(kind="dns", target="localhost"); p = add(kind="ping", target="127.0.0.1"); q = add(kind="web", target=u + "chunked", want="lo สวัส")
    check("a website with its text", fin(a, "up"), it(a)); check("a port", fin(b, "up"), it(b)); check("a name", fin(c, "up"), it(c)); check("a device", fin(p, "up") or it(p).get("why") == "not allowed", it(p)); check("a page in pieces", fin(q, "up"), it(q))
    t1 = add(kind="web", target=f"https://localhost:{sport}/"); t2 = add(kind="web", target=f"https://localhost:{sport}/", own=True); check("a certificate nobody knows", until(lambda: it(t1).get("why") == "certificate not trusted"), it(t1)); check("unless that is allowed", fin(t2, "up"), it(t2))
    n = add(kind="dns", target="no-such.invalid"); check("a name that is not there", until(lambda: it(n).get("why") == "no such name", 15), it(n))
    if "--hold" in sys.argv: L.hold(); raise SystemExit
    # it is down: known after the second look, one incident, and it ends by itself
    state["code"] = 503; call("/monitor/now", {"mid": a}); check("one slip is no outage", until(lambda: it(a).get("st") == "again") and it(a)["why"] == "status 503", it(a)); inc = lambda: [i for i in L.snap()["incidents"] if i["kind"] == "service_down"]; check("and no incident", not [i for i in inc() if i["title"] == u])
    call("/monitor/now", {"mid": a}); check("two are", fin(a, "down"), it(a)); check("an incident", until(lambda: [i for i in inc() if i["title"] == u and "503" in i["text"]]), inc())
    check("at most 50 while it is down", it(a)["score"] <= 50 and it(a)["up"]["d1"] < 100, it(a)); state["code"] = 200; state["body"] = "other"; call("/monitor/now", {"mid": a}); check("the text is missing", until(lambda: it(a)["why"] == "text not found"), it(a)); state["body"] = "สวัสดี"
    call("/monitor/now", {"mid": a}); check("works again", fin(a, "up")); o = call("/monitor?id=" + a, ck=staff)[1]; check("its outage has an end", len(o["gone"]) == 1 and o["gone"][0]["to"] > o["gone"][0]["from"], o["gone"]); check("the incident's cause is over", until(lambda: [i for i in inc() if i["title"] == u and i.get("clear")]), inc())
    check("a login page counts as working", (state.update(code=401, body="สวัสดี"), call("/monitor/now", {"mid": a}), time.sleep(2), it(a)["st"])[3] == "up")
    w.shutdown(); w.server_close(); call("/monitor/now", {"mid": b}); check("a closed port", until(lambda: it(b)["why"] == "refused"), it(b))
    for k in ({"kind": "web", "target": "ftp://x"}, {"kind": "web", "target": "http://a b/"}, {"kind": "web", "target": "http://u:p@x/"}, {"kind": "tcp", "target": "x", "port": 0}, {"kind": "tcp", "target": "10.0.0.0/24", "port": 80}, {"kind": "nmap", "target": "x"}, {"kind": "ping", "target": "-f x"}, {"kind": "ping", "target": "x", "every": 5}, {"kind": "web", "target": "http://x/", "name": ""}): check(f"refused: {k}", call("/monitor", {"name": "x", "every": 60, **k})[0] == 400)
    check("staff may look and check, not change", call("/monitors", ck=staff)[0] == 200 and call("/monitor/now", {"mid": a}, ck=staff)[0] == 200 and call("/monitor", {"name": "x", "kind": "ping", "target": "x"}, ck=staff)[0] == 403 == call("/monitor/delete", {"mid": a}, ck=staff)[0]); check("teachers have none of it", call("/monitors", ck=kru)[0] == 403 == call("/monitor?id=" + a, ck=kru)[0])
    v = it("old1234567"); check("the past is read", v["st"] == "off" and 99 < v["up"]["d30"] < 100 and v["up"]["d90"] < 100 and call("/monitor?id=old1234567")[1]["gone"][1]["why"] == "timeout", v)
    check("removed", call("/monitor/delete", {"mid": n})[0] == 200 and not it(n)); L.restart(); L.admin = L.login("admin", "test-password"); check("a restart keeps it", it(a)["name"] == u and len(call("/monitor?id=" + a)[1]["raw"]) > 4, it(a))
    g = L.audit(); check("log lines", "incident: service_down" in g and "added: tcp 127.0.0.1" in g and "removed" in g)
finally: L.end()
