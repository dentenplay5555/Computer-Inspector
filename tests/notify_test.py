#!/usr/bin/env python3
"""Tests the notifications: a copy of build/server, and stand-ins on this computer for Telegram, Discord, a webhook
and a mail server. Nothing is sent to anybody."""
import base64, email, email.policy, hashlib, hmac, http.server, json, os, re, socket, ssl, subprocess, sys, threading, time
from lab import Lab, until
got, fail = [], {}
class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        raw = self.rfile.read(int(self.headers["Content-Length"])); k = "tg" if "/bot" in self.path else "dc" if "/api/webhooks/" in self.path else "wh"
        got.append((k, self.path, json.loads(raw), self.headers, raw, time.time())); st, body = fail.get(k, [(200, {})]).pop(0) if fail.get(k) else (200, {})
        b = json.dumps(body).encode(); self.send_response(st); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *a): pass
web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); web.daemon_threads = True; threading.Thread(target=web.serve_forever, daemon=True).start(); W = f"http://127.0.0.1:{web.server_address[1]}"
mails = []
def smtp(ctx, mode):
    s = socket.create_server(("127.0.0.1", 0))
    def one(c):
        try:
            if mode == "tls": c = ctx.wrap_socket(c, server_side=True)
            f = c.makefile("rwb"); m = {"auth": "", "to": [], "tls": mode == "tls"}
            def say(x): f.write(x.encode() + b"\r\n"); f.flush()
            say("220 stand-in")
            while True:
                x = f.readline().decode().strip(); u = x.upper()
                if not x: return
                if u.startswith("EHLO"): say("250-stand-in"); say("250-STARTTLS" if mode == "starttls" and not m["tls"] else "250-8BITMIME"); say("250 AUTH PLAIN LOGIN")
                elif u == "STARTTLS": say("220 go"); c = ctx.wrap_socket(c, server_side=True); f = c.makefile("rwb"); m["tls"] = True
                elif u.startswith("AUTH PLAIN"):
                    m["auth"] = base64.b64decode(x[11:]).decode(); ok = m["auth"].endswith("\0pass wörd"); say("235 ok" if ok else "535 wrong name or password")
                elif u.startswith("MAIL"): say("250 ok")
                elif u.startswith("RCPT"): m["to"].append(x[9:-1]); say("550 nobody" if "nobody" in x else "250 ok")
                elif u == "DATA":
                    say("354 go"); d = b""
                    while not d.endswith(b"\r\n.\r\n"): d += f.readline()
                    m["msg"] = email.message_from_bytes(d[:-3], policy=email.policy.default); m["raw"] = d; mails.append(m); say("250 ok")
                elif u == "QUIT": say("221 bye"); return
        except (OSError, ssl.SSLError): pass
    def run():
        while True: c, _ = s.accept(); threading.Thread(target=one, args=(c,), daemon=True).start()
    threading.Thread(target=run, daemon=True).start(); return str(s.getsockname()[1])
TOK = "123456789:AAbbCCddEEffGGhhIIjjKKllMMnnOOpp"; now = int(time.time() * 1000); old = {"key": "own|x", "kind": "own", "title": "Old projector", "text": "", "pcs": [], "at": now - 7200000}
ch = lambda i, **k: {"id": i, "name": i, "kind": "webhook", "lang": "en", "on": True, "over": True, "wake": True, "least": 1, "remind": 60, "from": -1, "to": -1, "set": {"url": W + "/" + i, "secret": "k3y"}, **k}
L = Lab("note", env={"CI_NOTIFY_BASE": W}, files={"notify.json": {"channels": [ch("rem"), ch("taken")], "levels": {}}, "notify-state.json": {"open": [{"e": old, "lvl": 1, "taken": False, "told": {"rem": now - 7200000}}, {"e": {**old, "key": "own|y", "title": "Taken"}, "lvl": 1, "taken": True, "told": {"taken": now - 7200000}}], "wait": {}, "log": []}}); check, call = L.check, L.call
def add(kind, set, **k): r = call("/channels", {"kind": kind, "name": k.pop("name", kind), "lang": "en", "set": set, **k}); return r[1].get("cid") if r[0] == 200 else r[1]["error"]
def inc(title, **k): return call("/incident", {"title": title, **k})[1]["item"]
def last(k, has): return next((g for g in reversed(got) if g[0] == k and has in json.dumps(g[2], ensure_ascii=False)), None)
def of(i): return next(c for c in call("/channels")[1]["channels"] if c["id"] == i)
try:
    crt, key = L.tmp + "/t.crt", L.tmp + "/t.key"; subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", crt, "-days", "2", "-subj", "/CN=localhost"], capture_output=True, check=True); ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(crt, key)
    staff = L.user("it", "staff"); check("a reminder of what is open for two hours", until(lambda: last("wh", "Old projector"), 12) and last("wh", "Old projector")[2]["events"][0]["state"] == "reminder", got); check("none for what somebody took", not last("wh", "Taken"))
    call("/channels/delete", {"cid": "rem"}); call("/channels/delete", {"cid": "taken"})
    tg = add("telegram", {"token": TOK, "chat": "-100123"}, least=1); dc = add("discord", {"url": "https://discord.com/api/webhooks/1/abc"}, least=2); wh = add("webhook", {"url": W + "/hook", "secret": "s3cret"}, least=1); hq = time.localtime(); m = hq.tm_hour * 60 + hq.tm_min; quiet = add("webhook", {"url": W + "/quiet"}, name="quiet", least=1, **{"from": (m - 60) % 1440, "to": (m + 60) % 1440})
    # mail: an unknown certificate is refused until it is accepted
    P, P2 = smtp(ctx, "tls"), smtp(ctx, "starttls"); ms = {"host": "127.0.0.1", "port": P, "tls": "tls", "user": "it@school.test", "pass": "pass wörd", "from": "it@school.test", "to": "a@school.test, nobody@school.test"}
    e = add("email", ms, least=3, lang="th"); r = call("/channels/test", {"cid": e})[1]; fp = hashlib.sha256(ssl.PEM_cert_to_DER_cert(open(crt).read())).hexdigest(); check("a certificate nobody knows is refused, and named", not r["sent"] and r["why"].startswith("certificate") and r["fp"] == fp and not mails, r)
    r = call("/channels", {"cid": e, "kind": "email", "name": "mail", "lang": "th", "least": 3, "set": {**ms, "pass": "", "fp": fp}}); check("accepted, and the password is kept", r[0] == 200, r); r = call("/channels/test", {"cid": e})[1]; check("a test mail, one recipient refused", r["sent"] and "550" in r["why"] and mails[-1]["to"][0] == "a@school.test", r)
    x = mails[-1]["msg"]; check("thai in the mail", "ข้อความทดสอบ" in x["Subject"] and "ข้อความทดสอบ" in x.get_content() and x["To"] == "a@school.test" and x["Message-ID"] and x["Date"], x)
    e2 = add("email", {**ms, "port": P2, "tls": "starttls", "fp": fp}, least=3); r = call("/channels/test", {"cid": e2})[1]; check("starttls, the password only after it", r["sent"] and mails[-1]["tls"], r); e3 = add("email", {**ms, "port": P2, "tls": "starttls", "fp": fp, "pass": "no"}, least=3); r = call("/channels/test", {"cid": e3})[1]; check("a wrong password is said", not r["sent"] and "535" in r["why"], r); call("/channels/delete", {"cid": e3}); call("/channels/delete", {"cid": e2})
    check("the password does not follow to another server", call("/channels", {"cid": e, "kind": "email", "name": "mail", "lang": "th", "least": 3, "set": {**ms, "host": "localhost", "pass": ""}})[1]["error"] == "password again")
    # no secret comes back or is written where it does not belong
    raw = json.dumps(call("/channels")[1]); check("no secret is sent back", not any(s in raw for s in (TOK, "pass w", "s3cret", "/abc", "/hook")) and '"has_token": true' in raw, raw)
    # one incident: by severity, together, and its end
    if "--hold" in sys.argv: inc("เครื่องฉายห้อง 2 เสีย"); fail["dc"] = [(404, {"message": "Unknown Webhook"})]; call("/channels/test", {"cid": dc}); L.hold(); raise SystemExit
    a, b = inc("Projector broken", text="Room 2"), inc("Second thing"); check("both in one message", until(lambda: last("tg", "Projector broken"), 12) and "Second thing" in last("tg", "Projector broken")[2]["text"] and last("tg", "Projector")[1] == f"/bot{TOK}/sendMessage" and last("tg", "Projector")[2]["chat_id"] == "-100123", got)
    until(lambda: last("wh", "Projector broken")); w = last("wh", "Projector broken"); check("the webhook is signed", w[3]["X-Signature-256"] == "sha256=" + hmac.new(b"s3cret", w[4], hashlib.sha256).hexdigest() and w[2]["events"][0]["severity"] == "info", w); check("not for the channel from warning up", not last("dc", "Projector")); check("quiet hours: it waits", of(quiet)["waiting"] == 2 and not [g for g in got if g[1] == "/quiet"], of(quiet))
    call("/incident/set", {"id": a["id"], "st": "done"}); check("the end is told", until(lambda: last("tg", "[Resolved]"), 12) and "Projector broken" in last("tg", "[Resolved]")[2]["text"]); check("what nobody was told of ends quietly", of(quiet)["waiting"] == 1)
    # severity, critical in quiet hours, retries
    call("/channels/level", {"kind": "own", "level": 3}); fail["tg"] = [(429, {"ok": False, "description": "Too Many Requests", "parameters": {"retry_after": 2}})]; fail["dc"] = [(404, {"message": "Unknown Webhook"})]; fail["wh"] = []; n = len(mails); inc("Fire alarm @everyone")
    check("critical goes to discord, without calling everyone", until(lambda: last("dc", "Fire alarm"), 12) and last("dc", "Fire alarm")[2]["allowed_mentions"] == {"parse": []}); check("to the mail", until(lambda: len(mails) > n) and "วิกฤต" in mails[-1]["msg"]["Subject"]); check("in quiet hours too", until(lambda: [g for g in got if g[1] == "/quiet" and "Fire" in json.dumps(g[2])], 12))
    check("sent again after the time the other side asked for", until(lambda: len([g for g in got if g[0] == "tg" and "Fire alarm" in g[2]["text"]]) == 2, 15) and until(lambda: of(tg)["why"] == ""), of(tg)); check("a channel that is gone is not tried again", of(dc)["waiting"] == 0 and "Unknown Webhook" in of(dc)["why"], of(dc))
    call("/channels/level", {"kind": "own", "level": 0}); inc("Nothing"); fail["wh"] = [(500, {})]; call("/channels/level", {"kind": "own", "level": 2}); inc("Later"); check("an error of the other side is tried again later", until(lambda: of(wh)["why"].startswith("status 500") and of(wh)["waiting"] == 1, 12), of(wh)); L.restart(); L.admin = L.login("admin", "test-password"); check("a restart keeps what waits", of(wh)["waiting"] == 1, of(wh)); check("and sends it", until(lambda: len([g for g in got if g[1] == "/hook" and "Later" in json.dumps(g[2])]) == 2, 45)); check("level none is not sent", not last("tg", "Nothing") and not last("wh", "Nothing"))
    for k, s, why in (("telegram", {"token": "x", "chat": "1"}, "token"), ("telegram", {"token": TOK, "chat": "a b"}, "chat"), ("discord", {"url": "https://example.com/api/webhooks/1/a"}, "url"), ("discord", {"url": "http://discord.com/api/webhooks/1/a"}, "url"), ("webhook", {"url": "file:///etc/passwd"}, "url"), ("email", {**ms, "tls": "none"}, "no encryption"), ("email", {**ms, "to": "a@b>\r\nX: y"}, "bad value"), ("email", {**ms, "to": "a@b>x"}, "to"), ("sms", {}, "kind")): x = add(k, s); check(f"refused: {k} {why}", x == why, x)
    staff = L.login("it", "test-password-2"); check("only administrators", all(call(p, d, ck=staff)[0] == 403 for p, d in (("/channels", None), ("/channels", {}), ("/channels/test", {"cid": tg}), ("/channels/level", {"kind": "own", "level": 1}))))
    logs = L.audit() + L.log(); check("log lines without secrets", 'notification channel "telegram"' in logs and not any(s in logs for s in (TOK, "pass w", "s3cret"))); check("the file is the owner's only", os.name == "nt" or os.stat(L.tmp + "/notify.json").st_mode & 0o77 == 0)
finally: L.end()
