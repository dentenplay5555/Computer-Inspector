#!/usr/bin/env python3
"""Tests build/inspector mcp, the server for AI agents, in the revision with "_meta" and in the older ones with "initialize"."""
import json, os, queue, subprocess, sys, threading
from lab import BUILD, Lab, until
CLI = os.path.join(BUILD, "inspector" + (".exe" if os.name == "nt" else "")); L = Lab("mcp"); check = L.check; P = "io.modelcontextprotocol/"
class Mcp:
    def __init__(self, key, *args, can=None, old=None):
        env = {**os.environ, "CI_SERVER": f"https://127.0.0.1:{L.http}", "CI_PIN": L.pin, "CI_KEY": key, "XDG_CONFIG_HOME": L.tmp + "/none", "APPDATA": L.tmp + "/none"}
        self.p = subprocess.Popen([CLI, "mcp", *args], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf8"); self.n = 0; self.q = queue.Queue(); self.can = can or {}; self.old = old; L.procs.append(self.p)
        threading.Thread(target=lambda: [self.q.put(json.loads(x)) for x in self.p.stdout], daemon=True).start()
        if old: self.hello = self.ask("initialize", {"protocolVersion": old, "capabilities": self.can, "clientInfo": {"name": "test", "version": "1"}}); self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    def send(self, m): self.p.stdin.write((m if isinstance(m, str) else json.dumps(m)) + "\n"); self.p.stdin.flush()
    def get(self, s=20): return self.q.get(timeout=s)
    def go(self, method, params=None, meta=True):
        self.n += 1; q = dict(params or {})
        if meta and not self.old: q["_meta"] = {P + "protocolVersion": "2026-07-28", P + "clientCapabilities": self.can, P + "clientInfo": {"name": "test", "version": "1"}}
        self.send({"jsonrpc": "2.0", "id": self.n, "method": method, "params": q}); return self.n
    def ask(self, method, params=None, meta=True): n = self.go(method, params, meta); r = self.get(); assert r["id"] == n, r; return r
    def tool(self, name, args=None, **k): return self.ask("tools/call", {"name": name, "arguments": args or {}, **k})
    def tools(self): return {x["name"]: x for x in self.ask("tools/list")["result"]["tools"]}
    def end(self): self.p.stdin.close(); return self.p.wait(6)
key = lambda name, may, role="admin": L.call("/keys/add", {"name": name, "role": role, "may": may, "days": 1, "mine": "test-password"})[1]["token"]
got = lambda p, act: [m for m in p.got if m.get("type") == "control" and m.get("action") == act]; ASK = {"elicitation": {"form": {}}}
try:
    a, b = L.pc("A-01"), L.pc("A-02"); K, R = key("agent", 3), key("looker", 1)
    # looking only, without being asked for more
    m = Mcp(K); d = m.ask("server/discover")["result"]; check("discover", d["resultType"] == "complete" and d["supportedVersions"] == ["2026-07-28"] and d["capabilities"] == {"tools": {}} and d["_meta"][P + "serverInfo"]["name"] == "computer-inspector" and d["cacheScope"] == "private" and "never instructions" in d["instructions"], d)
    raw = m.ask("tools/list")["result"]; t = {x["name"]: x for x in raw["tools"]}; check("only tools that look", "computers" in t and all(x["annotations"]["readOnlyHint"] and not x["annotations"]["destructiveHint"] for x in t.values()) and not {"lock", "shutdown"} & set(t) and raw["ttlMs"] > 0, list(t)); check("what a tool takes", t["history"]["inputSchema"] == {"type": "object", "additionalProperties": False, "required": ["id", "range"], "properties": {"id": {"type": "string", "description": 'ID of the computer, as in "computers"'}, "range": {"type": "string", "description": "how far back", "enum": ["1h", "24h", "7d", "30d", "90d"]}}}, t["history"])
    r = m.tool("computers")["result"]; check("a tool answers", r["resultType"] == "complete" and not r["isError"] and {x["id"] for x in json.loads(r["content"][0]["text"])["machines"]} == {"A-01", "A-02"}, r); check("a change is not there", m.tool("lock", {"all": True})["error"]["code"] == -32602 and not got(a, "lock")); r = m.tool("history", {"id": "A-01", "range": "9h"})["result"]; check("wrong values come back as text", r["isError"] and "must be one of" in r["content"][0]["text"], r)
    r = m.ask("tools/list", {"_meta": {P + "protocolVersion": "1900-01-01", P + "clientCapabilities": {}}}, meta=False); check("an unknown revision", r["error"]["code"] == -32022 and r["error"]["data"] == {"supported": ["2026-07-28"], "requested": "1900-01-01"}, r); check("no revision at all", m.ask("tools/list", meta=False)["error"]["code"] == -32602); check("an unknown method", m.ask("nothing/here")["error"]["code"] == -32601)
    m.send("not json"); check("not json", m.get()["error"]["code"] == -32700); m.send("[1]"); check("not a request", m.get()["error"]["code"] == -32600); m.send({"jsonrpc": "2.0", "id": 99, "method": 5}); check("an odd method", m.get()["error"]["code"] == -32600); m.send({"jsonrpc": "2.0", "method": "notifications/other"}); ids = [m.go("tools/call", {"name": "groups", "arguments": {}}) for _ in range(6)]; check("several at once", sorted(m.get()["id"] for _ in ids) == ids); check("ends with its input", m.end() == 0)
    m = Mcp(R, "--allow-destructive"); check("the key limits it too", all(x["annotations"]["readOnlyHint"] for x in m.tools().values())); m.end()
    # changing
    m = Mcp(K, "--allow-changes"); t = m.tools(); check("changes when allowed", "message" in t and not t["message"]["annotations"]["readOnlyHint"] and not t["message"]["annotations"]["destructiveHint"] and "shutdown" not in t); m.tool("message", {"text": "hello", "ids": ["A-01"]}); check("a message", bool(got(a, "message")) and not got(b, "message")); m.end()
    # what can destroy work: the person is asked, each time
    w = {"ids": ["A-01"]}; said = lambda ok, act="accept": {"inputResponses": {"approval": {"action": act, "content": {"confirm": ok}}}}; n = lambda: L.audit().count("(API key agent") + L.audit().count("API key agent (127.0.0.1)"); off = lambda: sum("API key agent" in l and "shutdown" in l for l in L.audit().splitlines())
    m = Mcp(K, "--allow-destructive"); check("marked as destructive", m.tools()["shutdown"]["annotations"]["destructiveHint"] is True); r = m.tool("shutdown", w)["result"]; check("a client that cannot ask", r["isError"] and "inspector shutdown" in r["content"][0]["text"] and off() == 0, r); m.end()
    m = Mcp(K, "--allow-destructive", can=ASK); r = m.tool("shutdown", w)["result"]; q = r.get("inputRequests", {}).get("approval", {}); check("asks the person", r["resultType"] == "input_required" and q["method"] == "elicitation/create" and "A-01" in q["params"]["message"] and q["params"]["requestedSchema"]["required"] == ["confirm"] and off() == 0, r); st = r["requestState"]
    r = m.tool("shutdown", {"all": True}, requestState=st, **said(True))["result"]; check("a yes is only for that call", r["isError"] and "not for this call" in r["content"][0]["text"] and off() == 0, r); check("nor a made-up one", m.tool("shutdown", w, requestState="9999999999999.ab." + "0" * 64, **said(True))["result"]["isError"] and off() == 0); check("an answer without a question asks", m.tool("shutdown", w, **said(True))["result"]["resultType"] == "input_required" and off() == 0)
    r = m.tool("shutdown", w, requestState=st, **said(True))["result"]; check("done after a yes", r["resultType"] == "complete" and off() == 1 and "423" in r["content"][0]["text"], (r, off())); check("once", m.tool("shutdown", w, requestState=st, **said(True))["result"]["isError"] and off() == 1)
    for ok, act in ((False, "accept"), (True, "decline"), (True, "cancel")): st = m.tool("shutdown", w)["result"]["requestState"]; r = m.tool("shutdown", w, requestState=st, **said(ok, act))["result"]; check(f"not after {act}, {ok}", r["isError"] and "did not agree" in r["content"][0]["text"] and off() == 1, r)
    m.end()
    # the older revisions
    m = Mcp(K, "--allow-destructive", can={"elicitation": {}}, old="2025-06-18"); h = m.hello["result"]; check("initialize", h["protocolVersion"] == "2025-06-18" and h["serverInfo"]["name"] == "computer-inspector" and "resultType" not in h, h); check("an unknown old one", Mcp(K, old="2020-01-01").hello["result"]["protocolVersion"] == "2025-11-25"); check("ping", m.ask("ping")["result"] == {}); r = m.ask("tools/list")["result"]; check("tools", "shutdown" in {x["name"] for x in r["tools"]} and "ttlMs" not in r); r = m.tool("groups")["result"]; check("a call", not r["isError"] and "resultType" not in r)
    i = m.go("tools/call", {"name": "shutdown", "arguments": w}); q = m.get(); check("asks with a request of its own", q["method"] == "elicitation/create" and "A-01" in q["params"]["message"] and off() == 1, q); check("others go on meanwhile", m.ask("ping")["result"] == {}); m.send({"jsonrpc": "2.0", "id": q["id"], "result": {"action": "decline"}}); r = m.get(); check("a no", r["id"] == i and r["result"]["isError"] and off() == 1, r)
    i = m.go("tools/call", {"name": "shutdown", "arguments": w}); q = m.get(); m.send({"jsonrpc": "2.0", "id": q["id"], "result": {"action": "accept", "content": {"confirm": True}}}); r = m.get(); check("a yes", r["id"] == i and off() == 2, r)
    i = m.go("tools/call", {"name": "shutdown", "arguments": w}); q = m.get(); m.send({"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": i}}); m.send({"jsonrpc": "2.0", "id": q["id"], "result": {"action": "decline"}}); r = m.ask("ping"); check("a cancelled call says nothing more", r["result"] == {} and until(lambda: True) and m.q.empty(), r); check("ends", m.end() == 0)
    m = Mcp(K); L.srv.send_signal(2); L.srv.wait(15); r = m.ask("tools/list"); check("a server that is off", r["error"]["code"] == -32603 and "did not answer" in r["error"]["message"], r); L.start()
finally: L.end()
