#!/usr/bin/env python3
"""Tests the API with keys, and build/inspector, the command line that uses it, against a copy of build/server."""
import json, os, re, stat, subprocess, sys, time
from lab import BUILD, Lab, until
CLI = os.path.join(BUILD, "inspector" + (".exe" if os.name == "nt" else ""))
L = Lab("api"); check, call = L.check, L.call
def key(name, role="admin", may=3, days=30, mine="test-password", ck=None): return call("/keys/add", {"name": name, "role": role, "may": may, "days": days, "mine": mine}, ck=ck)
def api(k, name="", body=None): return call("/api/v1" + ("/" + name if name else ""), body, ck="", headers={"Authorization": "Bearer " + k})
try:
    a, b = L.pc("A-01"), L.pc("A-02"); a.more["cpu"] = 7
    if "--hold" in sys.argv: key("lab-script", "staff", 1); key("reports", "teacher", 2, 0); L.hold(); raise SystemExit
    staff = L.user("it", "staff")
    # keys
    s, full = key("everything"); K = full["token"]; R = key("reader", may=1)[1]["token"]; T = key("kru-key", "teacher", 2)[1]["token"]; C = key("changer", may=2)[1]["token"]
    check("a key is made", s == 200 and re.fullmatch(r"ci_[0-9a-f]{48}", K) and full["port"] == L.http, full); check("the password again", key("x", mine="wrong-password")[0] == 403); check("not for staff", key("x", ck=staff)[0] == 403 == call("/keys", ck=staff)[0])
    check("nonsense is refused", [key("reader")[1]["error"], key("")[0], key("y", role="boss")[0], key("y", may=4)[0], key("y", days=-1)[0]] == ["exists", 400, 400, 400, 400]); check("the key itself is kept nowhere", K not in open(L.tmp + "/api.json").read() + L.audit() + L.log() + json.dumps(call("/keys")[1])); check("only the owner reads the file", os.name == "nt" or stat.S_IMODE(os.stat(L.tmp + "/api.json").st_mode) == 0o600)
    # who may what
    names = lambda k: {o["name"]: o["kind"] for o in api(k)[1]["operations"]}
    check("no key, no answer", call("/api/v1", ck="")[0] == 401 == api("ci_" + "0" * 48)[0] == call("/api/v1/computers", ck=L.admin)[0]); check("a key opens nothing else", [call(p, ck="", headers={"Authorization": "Bearer " + K})[0] for p in ("/snapshot", "/users", "/keys", "/inventory")] == [401] * 4); check("and no login by cookie", call("/snapshot", ck="ci_session=" + K)[0] == 401)
    check("a list for each key", set(names(R).values()) == {"read"} and "shutdown" in names(K) and "shutdown" not in names(C) and "inventory" not in names(T) and "message" in names(T), names(T))
    s, j = api(R, "computers"); check("computers", s == 200 and {m["id"]: m["cpu"] for m in j["machines"]}.keys() == {"A-01", "A-02"}, j); check("a reader changes nothing", api(R, "message", {"text": "x", "all": True})[0] == 403 and api(C, "shutdown", {"all": True})[0] == 403 and api(T, "inventory")[0] == 403)
    check("arguments are looked at", [api(K, "message", {"text": "x"})[1]["error"], api(K, "message", {"text": "x", "ids": ["A-01"], "all": True})[1]["error"], api(K, "message", {"all": True})[1]["error"], api(K, "lock", {"all": "yes"})[0], api(K, "history?id=A-01&range=2h")[0], api(K, "lock", {"all": True, "action": "shutdown"})[1]["error"], api(K, "nothing")[0], api(K, "computers", {})[0], api(K, "message")[0]] == ['needs "ids", "group" or "all"', 'only one of "ids", "group" and "all"', 'needs "text"', 400, 400, 'unknown "action"', 404, 405, 405])
    bad = [n for n, k in names(K).items() if k == "read" and not any(x["need"] for o in api(K)[1]["operations"] if o["name"] == n for x in o["args"]) and api(K, n)[0] != 200]; check("everything that only looks works", bad == [], bad); check("with values", api(K, "history?id=A-01&range=1h")[0] == 200 == api(K, "ai-usage?days=7")[0] and api(K, "timeline?pc=A-01&q=joined")[1]["entries"][0]["what"] == "agent A-01 joined")
    got = lambda p, act: [m for m in p.got if m.get("type") == "control" and m.get("action") == act]
    api(C, "message", {"text": "hello", "ids": ["A-01"]}); check("a message arrives only there", until(lambda: got(a, "message")) and not got(b, "message"), a.got[-2:]); check("the audit log names the key", until(lambda: "API key changer (127.0.0.1)" in L.audit()) and "not allowed for this key: shutdown" in L.audit())
    s, i = api(C, "incident-new", {"title": "Printer", "ids": ["A-02"]}); s2, i2 = api(C, "incident-update", {"incident": i["item"]["id"], "state": "work", "note": "looking"}); check("an incident", s == 200 == s2 and i2["item"]["st"] == "work" and i["item"]["by"] == "API key changer", (i, i2)); check("open ones", [x["title"] for x in api(R, "incidents-open")[1]["incidents"]] == ["Printer"] or until(lambda: [x["title"] for x in api(R, "incidents-open")[1]["incidents"]] == ["Printer"]))
    n = [api(R, "groups")[0] for _ in range(130)]; check("too many requests are held back", 429 in n and n[:50] == [200] * 50, n.count(429)); time.sleep(3)
    # the command line
    home = L.tmp + "/home"; os.mkdir(home); env = {k: v for k, v in os.environ.items() if not k.startswith("CI_")}; env.update(HOME=home, APPDATA=home, XDG_CONFIG_HOME=home); pin = L.pin
    def cli(*w, inp="", e=None): p = subprocess.run([CLI, *w], input=inp, env={**env, **(e or {})}, capture_output=True, text=True, encoding="utf8", timeout=30); return p.returncode, p.stdout, p.stderr
    url = f"https://127.0.0.1:{L.http}"; check("not connected yet", cli("computers")[0] == 2 and "login" in cli("computers")[2]); check("an unknown certificate stops it", cli("login", url, inp=K)[0] == 2 and cli("login", url, "--pin", "0" * 32, inp=K)[0] == 1); check("no open connections", cli("login", "http://127.0.0.1:1", inp=K)[0] == 2); r = cli("login", url, "--pin", pin, inp=K + "\n"); check("login", r[0] == 0 and "everything" in r[1] and K not in r[1] + r[2], r)
    f = home + "/computer-inspector/cli.json"; check("its file is the owner's", os.name == "nt" or stat.S_IMODE(os.stat(f).st_mode) == 0o600); r = cli("computers"); check("a table", r[0] == 0 and r[1].startswith("ID") and "A-01" in r[1] and "STATUS" in r[1], r); check("json", {m["id"] for m in json.loads(cli("computers", "--json")[1])["machines"]} == {"A-01", "A-02"}); check("help", "shutdown" in cli("help")[1] and "--text" in cli("help", "message")[1])
    a.got.clear(); r = cli("message", "--text", "ห้านาที", "A-01"); check("a message in Thai, the rest are computers; no answer is a failure", r[0] == 1 and "504" in r[1] and until(lambda: got(a, "message") and "ห้านาที" in json.dumps(got(a, "message"), ensure_ascii=False)), r); check("values by order", cli("history", "A-01", "1h")[0] == 0); r = cli("shutdown", "A-01"); check("asks before it destroys", r[0] == 2 and "--yes" in r[2] and not got(a, "shutdown"), r); r = cli("shutdown", "A-01", "--yes"); check("--yes goes on, and the server's own computer stays on", r[0] == 1 and "423" in r[1] and not got(a, "shutdown"), r)
    check("mistakes", [cli(*w)[0] for w in (("nothing",), ("lock",), ("lock", "--what", "x"), ("history", "A-01", "2h"), ("container-log", "A-01", "x", "--lines", "many"))] == [2, 1, 2, 1, 2]); check("another server does not get the key", cli("computers", e={"CI_SERVER": "https://127.0.0.1:1"})[0] == 2); check("settings from outside", cli("computers", e={"CI_KEY": R})[0] == 0 and cli("lock", "--all", e={"CI_KEY": R})[0] == 2)
    # the documentation is made from the same table
    doc = open(os.path.join(BUILD, "..", "docs", "api.md"), encoding="utf8").read() if os.path.exists(os.path.join(BUILD, "..", "docs", "api.md")) else ""; ops = api(K)[1]["operations"]; new = open(L.tmp + "/ops.json", "w"); json.dump(ops, new); new.close()
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import api_doc; text = api_doc.table(ops)
    if "--write" in sys.argv: api_doc.write(text); doc = text
    check("docs/api.md is up to date (else: tests/api_test.py --write)", text in doc)
    # the end of a key
    x = L.user("second", "admin"); call("/keys/add", {"name": "of-second", "role": "admin", "may": 3, "days": 1, "mine": "test-password-2"}, ck=x); S = json.loads(L.raw)["token"]; check("another administrator's key", api(S)[0] == 200); call("/users/set", {"name": "second", "on": False, "mine": "test-password"}); check("ends with the account", api(S)[0] == 403)
    L.restart(); L.admin = L.login("admin", "test-password"); check("a restart keeps keys", api(R)[0] == 200); i = next(x["id"] for x in call("/keys")[1]["keys"] if x["name"] == "reader"); check("deleted at once", call("/keys/delete", {"key": i})[0] == 200 and api(R)[0] == 401 and call("/keys/delete", {"key": i})[0] == 404)
    L.srv.send_signal(2); L.srv.wait(15); d = json.load(open(L.tmp + "/api.json")); next(x for x in d["keys"] if x["name"] == "everything")["until"] = 1000; json.dump(d, open(L.tmp + "/api.json", "w")); L.start(); check("over when its time is over", api(K)[0] == 401 and "over" in api(K)[1]["error"])
finally: L.end()
