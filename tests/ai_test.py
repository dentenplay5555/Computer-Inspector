#!/usr/bin/env python3
"""Tests the AI usage: build/agent reads made-up records of six tools in a folder of its own, and a copy of build/server
keeps what made-up computers say."""
import json, os, random, shutil, sqlite3, subprocess, sys, tempfile, time
from lab import BUILD, Lab, until
H = tempfile.mkdtemp(prefix="ci-ai-home-"); EXE = os.path.join(BUILD, "agent" + (".exe" if os.name == "nt" else "")); now = time.time(); SECRET = "my secret question"
iso = lambda ago=0: time.strftime("%Y-%m-%dT%H:%M:%S.123Z", time.gmtime(now - ago)); day = lambda ago=0: time.strftime("%Y-%m-%d", time.localtime(now - ago)); D = 86400
def put(p, rows, mode="w"):
    p = os.path.join(H, p); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, mode, encoding="utf8").write("".join(json.dumps(r) + "\n" for r in rows) if isinstance(rows, list) else json.dumps(rows)); return p
cl = lambda i, out, ago=0, m="claude-x": {"type": "assistant", "timestamp": iso(ago), "uuid": "u" + i, "cwd": "/secret-project", "message": {"id": i, "model": m, "content": [{"type": "text", "text": SECRET}], "usage": {"input_tokens": 10, "output_tokens": out, "cache_read_input_tokens": 1000, "cache_creation_input_tokens": 50}}}
cx = lambda i, c, o, **k: {"type": "event_msg", "timestamp": iso(), "payload": {"type": "token_count", "info": {"total_token_usage": {"input_tokens": i, "cached_input_tokens": c, "output_tokens": o}, "last_token_usage": {"input_tokens": 7, "cached_input_tokens": 0, "output_tokens": 3}}, "rate_limits": {"primary": {"used_percent": 42.5, "window_minutes": 300, "resets_at": int(now) + 3600}}}, **k}
C = put(".claude/projects/-secret-project/a.jsonl", [{"type": "user", "timestamp": iso(), "message": {"content": SECRET + ' "usage"'}}, cl("m1", 5), cl("m1", 80), cl("m2", 20, D), cl("old", 9, 100 * D), cl("s", 9, 0, "<synthetic>")])
put(".claude/projects/-secret-project/b/copy.jsonl", [cl("m1", 80), cl("m3", 1, 0, "claude-y")])         # a session that was carried on in another file
X = put(".codex/sessions/2026/12/24/r-1.jsonl", [{"type": "turn_context", "timestamp": iso(), "payload": {"model": "gpt-x"}}, cx(100, 40, 10), cx(100, 40, 10), cx(300, 140, 30)]); put(".codex/archived_sessions/r-1.jsonl", [cx(300, 140, 30)])
put(".gemini/tmp/h1/chats/session-1.json", {"messages": [{"id": "g1", "type": "user", "content": SECRET}, {"id": "g2", "type": "gemini", "timestamp": iso(), "model": "gemini-x", "tokens": {"input": 100, "output": 5, "cached": 60, "thoughts": 7, "tool": 1, "total": 113}}]}); put(".gemini/tmp/h1/chats/session-2.jsonl", [{"id": "g3", "type": "gemini", "timestamp": iso(), "model": "gemini-x", "tokens": {"input": 10, "output": 1, "cached": 0, "total": 11}}])
put(".qwen/projects/p/chats/q.jsonl", [{"uuid": "q1", "type": "assistant", "timestamp": iso(), "model": "qwen-x", "usageMetadata": {"promptTokenCount": 90, "cachedContentTokenCount": 30, "candidatesTokenCount": 8, "thoughtsTokenCount": 2}}])
put(".copilot/session-state/s/events.jsonl", [{"id": "e1", "type": "session.usage_record", "timestamp": iso(), "data": {"usage": {"model": "cop-x", "inputTokens": 100, "outputTokens": 50, "cacheReadTokens": 10, "cacheWriteTokens": 20, "accounting": {"sourceSessionId": "s", "sequence": 1}}}}] * 2)
oc = lambda i, **k: {"id": i, "role": "assistant", "modelID": "oc-x", "time": {"created": int(now * 1000)}, "tokens": {"input": 11, "output": 4, "reasoning": 1, "cache": {"read": 3, "write": 2}}, **k}
put(".local/share/opencode/storage/message/s/msg_1.json", oc("o1")); db = sqlite3.connect(os.path.join(H, ".local/share/opencode/opencode.db")); db.execute("CREATE TABLE message (id TEXT, session_id TEXT, time_created INTEGER, data TEXT)"); o2 = oc("x"); del o2["id"]
db.executemany("INSERT INTO message VALUES (?,?,?,?)", [("o1", "s", int(now * 1000), json.dumps(oc("o1"))), ("o2", "s", int(now * 1000), json.dumps(o2)), ("o3", "s", int(now * 1000), json.dumps({"role": "user", "text": SECRET}))]); db.commit()
env = {k: v for k, v in os.environ.items() if k not in ("CLAUDE_CONFIG_DIR", "CODEX_HOME", "GEMINI_DATA_DIR", "QWEN_DATA_DIR", "COPILOT_HOME", "XDG_DATA_HOME", "OPENCODE_DATA_DIR")}; env.update(HOME=H, USERPROFILE=H)
if "--reader" in sys.argv:                    # only that: Windows, where the server has no openssl to test with
    class L: check = staticmethod(lambda w, ok, m="": print(("ok    " if ok else "WRONG ") + w, "" if ok else m)); call = None; end = staticmethod(lambda: None)
else: L = Lab("ai")
check, call = L.check, L.call
try:
    p = subprocess.Popen([EXE, "--ai-usage", "again"], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf8"); raw = p.stdout.readline(); d = json.loads(raw)["tools"]; T = day()
    check("claude: once for each answer, the last count, 90 days", d["claude"]["days"] == {T: {"claude-x": [1, 10, 80, 1000, 50], "claude-y": [1, 10, 1, 1000, 50]}, day(D): {"claude-x": [1, 10, 20, 1000, 50]}}, d["claude"])
    check("codex: differences of the sum, without repeats and the archived copy", d["codex"]["days"] == {T: {"gpt-x": [2, 160, 30, 140, 0]}} and d["codex"]["limit"]["used"] == 42.5, d["codex"]); check("gemini, both kinds of file", d["gemini"]["days"] == {T: {"gemini-x": [2, 51, 13, 60, 0]}}, d["gemini"]); check("qwen", d["qwen"]["days"] == {T: {"qwen-x": [1, 60, 10, 30, 0]}}, d["qwen"]); check("copilot", d["copilot"]["days"] == {T: {"cop-x": [1, 70, 50, 10, 20]}}, d["copilot"])
    check("opencode, files and database", d["opencode"]["days"] == {T: {"oc-x": [2, 22, 10, 6, 4]}}, d.get("opencode")); check("nothing but numbers leaves", "secret" not in raw, raw[:300])
    # half a line, then the rest of it; a session that goes on
    s = json.dumps(cl("m4", 7)) + "\n"; open(C, "a").write(s[:40]); p.stdin.write("\n"); p.stdin.flush(); a = json.loads(p.stdout.readline())["tools"]; open(C, "a").write(s[40:]); put(X, [cx(310, 140, 31)], "a"); time.sleep(.05); p.stdin.write("\n"); p.stdin.flush(); b = json.loads(p.stdout.readline())["tools"]
    check("only what is new is added", a == d and b["claude"]["days"][T]["claude-x"] == [2, 20, 87, 2000, 100] and b["codex"]["days"][T]["gpt-x"] == [3, 170, 31, 140, 0], (a["claude"], b["claude"], b["codex"])); p.stdin.close(); p.wait(5)
    if "--reader" in sys.argv: raise SystemExit
    # the server
    random.seed(4); pcs = {}
    def say(i, who, tools): pcs[i].send({"type": "look_ack", "n": 0, "ok": True, "data": {"ai": True, "who": who, "tools": tools}})
    for i in ("A-01", "A-02", "A-03"): pcs[i] = L.pc(i, head={"ai": True})
    check("asked after connecting", until(lambda: any(m.get("what") == "ai" for m in pcs["A-01"].got)))
    if "--hold" in sys.argv:
        for i, who, tl in (("A-01", "mali", {"claude": ["claude-opus-5-6", "claude-haiku-5-5"], "codex": ["gpt-x"]}), ("A-02", "somchai", {"gemini": ["gemini-x"], "claude": ["claude-sonnet-5-6"]}), ("A-03", "nid", {"opencode": ["oc-x"]})):
            say(i, who, {t: {"days": {day(k * D): {m: [random.randint(5, 90), random.randint(2000, 90000), random.randint(1000, 60000), random.randint(10**5, 9 * 10**6), random.randint(0, 10**5)] for m in ms} for k in range(80) if random.random() < .6}, **({"limit": {"used": 63, "minutes": 300, "resets": int(now) + 7000}} if t == "codex" else {})} for t, ms in tl.items()})
        L.hold(); raise SystemExit
    staff, kru = L.user("it", "staff"), L.user("kru", "teacher"); say("A-01", "mali", b); say("A-02", "x\n<b>", {"claude": {"days": {T: {"m\u0001": [1, 2, 3, 4, 5], "bad": [1, -2, 3, 4, 5], "worse": "x"}, "2026-99": {}, "../../x": {"m": [1, 1, 1, 1, 1]}}}, "evil": {"days": {T: {"m": [1, 1, 1, 1, 1]}}}}); get = lambda n=30, ck=None: call(f"/ai?days={n}", ck=ck)[1]
    until(lambda: len(get()["rows"]) >= 8); g = get(); r = next(x for x in g["rows"] if x["model"] == "claude-x"); check("added up over days", (r["pc"], r["who"], r["n"], r["in"], r["out"], r["read"], r["write"], r["last"]) == ("A-01", "mali", 3, 30, 107, 3000, 150, T), r); check("only today", next(x for x in get(1)["rows"] if x["model"] == "claude-x")["n"] == 2); check("limits", [x["used"] for x in g["limits"]] == [42.5], g["limits"]); e = [x for x in g["rows"] if x["pc"] == "A-02"]; check("what is not in order is left out", len(e) == 1 and e[0]["model"] == "m" and e[0]["who"] == "x<b>", e)
    check("asked again", call("/ai/ask", {}, ck=staff)[1]["n"] == 3 and until(lambda: sum(m.get("what") == "ai" for m in pcs["A-01"].got) == 2)); check("not for teachers", call("/ai?days=7", ck=kru)[0] == 403 == call("/ai/ask", {}, ck=kru)[0] and call("/ai?days=7", ck=staff)[0] == 200 and call("/ai?days=8")[0] == 400)
    L.restart(); L.admin = L.login("admin", "test-password"); check("a restart keeps it", len(get()["rows"]) == len(g["rows"])); L.pc("A-01"); call("/forget", {"id": "A-01"}); check("removed with the computer", until(lambda: {x["pc"] for x in get()["rows"]} == {"A-02"}), get()["rows"])
finally: db.close(); shutil.rmtree(H, ignore_errors=True); L.end()
