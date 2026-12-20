#!/usr/bin/env python3
"""Security tests for Limited Host Control (guide section 9).

  python3 tests/ctl_tests.py agent  [--agent build/agent]
      Feeds ctl messages to the real agent binary in --ctl-stdin mode (no network).
      It will pop up some notifications (msg). It never allows "lock" in its policy.

  python3 tests/ctl_tests.py server --password <teacher password> [--host 127.0.0.1]
      Needs the server running. Uses virtual agents CTL-01..CTL-03 and the teacher login.

Prints a PASS/FAIL table (save it with `| tee` for the report). Exit code 1 if any FAIL.
Only the Python standard library is used.
"""
import argparse, http.client, json, os, shutil, subprocess, sys, tempfile, time, uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ciproto import (Agent, KeyStore, Refused, Dashboard, TLS, BUILD, pin_matches,
                     pin_from_args, join_key_from_args)

RESULTS = []

def check(name, ok, detail=""):
    RESULTS.append((name, bool(ok), detail))
    print(("PASS  " if ok else "FAIL  ") + name + (f"   [{detail}]" if detail else ""), flush=True)

# ------------------------------------------------------------------ agent side
POLICY = {"allow": ["msg"], "close_allow": [], "shutdown_min_delay_s": 30, "show_notice": True}

def agent_run(exe_src, lines, policy="default", flags=(), perm=0o644, gap=0.0, timeout=120):
    """Copy the agent next to a temp agent.policy, feed lines on stdin, return the acks."""
    d = tempfile.mkdtemp(prefix="ci-ctl-")
    exe = os.path.join(d, "agent")
    shutil.copy(exe_src, exe)
    os.chmod(exe, 0o755)
    if policy is not None:
        p = os.path.join(d, "agent.policy")
        with open(p, "w") as f:
            json.dump(POLICY if policy == "default" else policy, f)
        os.chmod(p, perm)
    proc = subprocess.Popen([exe, "--ctl-stdin", *flags], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True)
    try:
        for l in lines:
            proc.stdin.write(l + "\n")
            proc.stdin.flush()
            if gap:
                time.sleep(gap)
        proc.stdin.close()
        out = proc.stdout.read()
        proc.wait(timeout=timeout)
    except Exception:
        proc.kill()
        raise
    finally:
        shutil.rmtree(d, ignore_errors=True)
    acks = []
    for l in out.splitlines():
        if l.startswith("{"):
            try:
                acks.append(json.loads(l))
            except ValueError:
                pass
    return acks

def ctl(cid, act="msg", ttl=5000, args="__default__", **extra):
    m = {"type": "ctl", "cid": cid, "act": act, "ttl": ttl}
    m["args"] = ({"text": "hello"} if act == "msg" else {}) if args == "__default__" else args
    m.update(extra)
    return m

def agent_tests(a):
    exe = a.agent
    if not os.path.exists(exe):
        sys.exit(f"{exe} not found: build the agent first")
    by_cid = lambda acks: {x["cid"]: x for x in acks}

    # 1) bad input -> bad_args, never a crash
    cases = [
        ("unknown act", ctl("b01", act="rm", args={}), "bad_args"),
        ("act is a number", ctl("b02", act=5, args={}), "bad_args"),
        ("args is an array", ctl("b03", args=[]), "bad_args"),
        ("msg without text", ctl("b04", args={}), "bad_args"),
        ("msg with an extra arg", ctl("b05", args={"text": "hi", "x": 1}), "bad_args"),
        ("unknown top-level field", ctl("b06", foo=1), "bad_args"),
        ("text of 1 MB", ctl("b07", args={"text": "x" * 1_000_000}), "bad_args"),
        ("text with only NUL/ESC", ctl("b08", args={"text": "\u0000\u001b"}), "bad_args"),
        ("ttl negative", ctl("b09", ttl=-5), "bad_args"),
        ("ttl zero", ctl("b10", ttl=0), "bad_args"),
        ("ttl too big", ctl("b11", ttl=999999), "bad_args"),
        ("ttl as string", ctl("b12", ttl="5000"), "bad_args"),
        ("ttl as float", ctl("b13", ttl=5.5), "bad_args"),
        ("lock when policy only allows msg", ctl("b14", act="lock"), "denied_policy"),
        # after step 8 (close_app) this must become denied_policy:
        ("close_app (not built yet)", ctl("b15", act="close_app", args={"name": "../../bin/sh"}), "bad_args"),
    ]
    acks = by_cid(agent_run(exe, [json.dumps(c[1]) for c in cases]))
    for name, msg, want in cases:
        got = acks.get(msg["cid"], {})
        check(f"agent: {name}", got.get("ok") is False and got.get("why") == want, f"got {got.get('why')!r}, want {want!r}")

    # 2) invalid cid is never echoed
    bad_cid = [ctl(5), ctl("a b;rm -rf ~"), {k: v for k, v in ctl("x").items() if k != "cid"}]
    acks = agent_run(exe, [json.dumps(m) for m in bad_cid])
    check("agent: bad/missing cid -> bad_args with empty cid",
          len(acks) == 3 and all(x["cid"] == "" and x["why"] == "bad_args" for x in acks), f"{len(acks)} acks")

    # 3) text must never run anything (marker file must not appear)
    marker = f"/tmp/ci_pwn_{uuid.uuid4().hex}"
    texts = ["; touch " + marker, "$(touch " + marker + ")", "`touch " + marker + "`", "'\"; touch " + marker + " #",
             "a\nb\tc \u001b[31mred", "สวัสดี 😀 ผสม", "-x --help", "\u202eevil", "a\u0000b"]
    msgs = [ctl(f"i{n:02d}", args={"text": t}) for n, t in enumerate(texts)]
    acks = by_cid(agent_run(exe, [json.dumps(m) for m in msgs], gap=0.6))
    check("agent: no process ran a command from the text", not os.path.exists(marker))
    if os.path.exists(marker):
        os.remove(marker)
    check("agent: injection texts were handled (ok or failed, never a crash)",
          all(m["cid"] in acks and acks[m["cid"]]["why"] in ("", "failed") for m in msgs),
          ", ".join(f"{k}:{v['why'] or 'ok'}" for k, v in sorted(acks.items())))

    # 4) same cid twice
    acks = agent_run(exe, [json.dumps(ctl("dup1")), json.dumps(ctl("dup1"))])
    check("agent: repeated cid is dropped (one ack only)", sum(1 for x in acks if x["cid"] == "dup1") == 1)

    # 5) policy
    acks = agent_run(exe, [json.dumps(ctl("p1"))], policy=None)
    check("agent: no agent.policy -> denied_policy", acks and acks[0]["why"] == "denied_policy")
    acks = agent_run(exe, [json.dumps(ctl("p2"))], perm=0o666)
    check("agent: policy writable by others is refused -> denied_policy", acks and acks[0]["why"] == "denied_policy")
    acks = agent_run(exe, [json.dumps(ctl("p3"))], flags=("--no-control",))
    check("agent: --no-control -> denied_policy", acks and acks[0]["why"] == "denied_policy")

    # 6) 100 commands at once: no hang, every command gets an answer
    t0 = time.time()
    acks = agent_run(exe, [json.dumps(ctl(f"f{n:03d}")) for n in range(100)])
    busy = sum(1 for x in acks if x["why"] == "busy")
    check("agent: 100 commands at once, no hang, every one answered", len(acks) == 100,
          f"{len(acks)} acks, {busy} busy, {time.time() - t0:.1f}s")
    print("NOTE: 'ctl before sign-in is dropped' is checked in agent/main.cpp (`if (!authed) break;`); "
          "test it by hand by sending a ctl frame on a connection that has not signed in.")

# ------------------------------------------------------------------ server side
def raw(dash, method, path, body=None, headers=None, cookie=True):
    """One https request with the certificate pin checked. Returns (status, json or None)."""
    c = http.client.HTTPSConnection(dash.host, dash.port, context=TLS, timeout=15)
    try:
        c.connect()
        if not pin_matches(dash.pin, c.sock.getpeercert(binary_form=True)):
            raise Refused("certificate does not match the pin")
        h = {}
        if body is not None:
            h["Content-Type"] = "application/json"
        if cookie and dash.cookie:
            h["Cookie"] = dash.cookie
        h.update(headers or {})
        c.request(method, path, json.dumps(body) if body is not None else None, h)
        r = c.getresponse()
        data = r.read()
        try:
            return r.status, json.loads(data)
        except ValueError:
            return r.status, None
    finally:
        c.close()

def next_ctl(ag, timeout=5):
    end = time.time() + timeout
    while time.time() < end:
        t = ag.ws.recv(max(0.1, end - time.time()))
        if t is None:
            continue
        m = json.loads(t)
        if m.get("type") == "ctl":
            return m
        ag._handle(m)
    return None

def server_tests(a):
    pin = pin_from_args(a.pin, a.pin_file)
    jk = join_key_from_args(a.join_key, a.join_key_file)
    store = KeyStore(a.key_file, pin)
    dash = Dashboard(a.host, a.http_port, pin, a.password)
    H = {"X-CI-Token": "ci-dashboard"}
    api = lambda method, path, body=None, headers=H, cookie=True: raw(dash, method, path, body, headers, cookie)
    agents = {}

    def agent(aid):
        if aid not in agents:
            agents[aid] = Agent(a.host, a.port, pin, aid, store, jk).connect()
        return agents[aid]

    def alive(aid):     # metrics: the server only accepts commands for computers that sent data in the last 30 s
        agent(aid).send({"type": "metrics", "id": aid, "os": "linux", "ts": int(time.time() * 1000), "cpu": 10.0,
                         "ram": {"per": 40.0}, "net": {"rx_kbps": 1.0, "tx_kbps": 1.0}, "disk": {"per": 30.0}})

    def send_cmd(aid, act="lock", args=None, d=None):
        d = d or dash
        body = {"id": aid, "act": act}
        if args is not None:
            body["args"] = args
        alive(aid)
        st, j = raw(d, "POST", "/ctl/prepare", body, H)
        if st != 200:
            return st, None, None
        st, j2 = raw(d, "POST", "/ctl/confirm", {"token": j["token"]}, H)
        return st, j2, j

    def result(cid, tries=20):
        for _ in range(tries):
            st, j = api("GET", "/ctl/result?cid=" + cid, headers={})
            if st == 200 and j and j["state"] != "pending":
                return j
            time.sleep(0.3)
        return j

    for aid in ("CTL-01", "CTL-02", "CTL-03"):
        alive(aid)

    # who may call
    st, _ = api("POST", "/ctl/prepare", {"id": "CTL-01", "act": "lock"}, cookie=False)
    check("server: no login -> 401", st == 401, st)
    st, _ = api("POST", "/ctl/prepare", {"id": "CTL-01", "act": "lock"}, headers={})
    check("server: no X-CI-Token header (CSRF) -> 403", st == 403, st)
    st, _ = api("POST", "/ctl/prepare", {"id": "CTL-01", "act": "lock"}, headers={**H, "Origin": "https://evil.example"})
    check("server: foreign Origin (CSRF) -> 403", st == 403, st)

    # bad requests
    bads = [{"id": "CTL-01", "act": "rm"}, {"id": "CTL-01", "act": 5}, {"id": "CTL-01", "act": "msg"},
            {"id": "CTL-01", "act": "msg", "args": {"text": "x" * 801}}, {"id": "CTL-01", "act": "msg", "args": {"text": "\u0000"}},
            {"id": "CTL-01", "act": "lock", "args": {"x": 1}}, {"id": "CTL-01", "act": "close_app", "args": {"name": "sh"}}]
    sts = [api("POST", "/ctl/prepare", b)[0] for b in bads]
    check("server: bad act/args/text -> 400 every time", all(s == 400 for s in sts), sts)
    st, _ = api("POST", "/ctl/prepare", {"id": "NOPE-99", "act": "lock"})
    check("server: unknown computer -> 404", st == 404, st)

    # happy path + what the agent receives
    origin = {**H, "Origin": f"https://{a.host}:{a.http_port}"}
    alive("CTL-01")
    st, p = raw(dash, "POST", "/ctl/prepare", {"id": "CTL-01", "act": "msg", "args": {"text": "สวัสดี test"}}, origin)
    check("server: prepare ok (same-site Origin allowed)", st == 200 and p and p.get("token") and p.get("name"), st)
    st, c = raw(dash, "POST", "/ctl/confirm", {"token": p["token"]}, origin)
    check("server: confirm ok", st == 200 and c and c.get("cid"), st)
    m = next_ctl(agent("CTL-01"))
    check("agent receives exactly type/cid/act/ttl/args",
          m and set(m) == {"type", "cid", "act", "ttl", "args"} and m["act"] == "msg"
          and m["args"] == {"text": "สวัสดี test"} and 1000 <= m["ttl"] <= 30000, m)
    st, _ = api("POST", "/ctl/confirm", {"token": p["token"]})
    check("server: token is single use -> 404", st == 404, st)

    # an ack from another computer must not count
    agent("CTL-02").send({"type": "ctl_ack", "cid": m["cid"], "ok": True, "why": ""})
    time.sleep(0.5)
    r = result(m["cid"], tries=2)
    check("server: ack from a different agent is ignored (still pending)", r and r["state"] == "pending", r)
    agent("CTL-01").send({"type": "ctl_ack", "cid": m["cid"], "ok": True, "why": ""})
    r = result(m["cid"])
    check("server: ack from the right agent -> state ok", r and r["state"] == "ok", r)

    # denied, and text from an agent never gets through as is
    st, c, _ = send_cmd("CTL-01", "lock")
    m = next_ctl(agent("CTL-01"))
    agent("CTL-01").send({"type": "ctl_ack", "cid": m["cid"], "ok": False, "why": "denied_policy"})
    r = result(c["cid"])
    check("server: denied_policy is shown as denied", r and r["state"] == "denied" and r["why"] == "denied_policy", r)
    st, c, _ = send_cmd("CTL-02", "lock")
    m = next_ctl(agent("CTL-02"))
    agent("CTL-02").send({"type": "ctl_ack", "cid": m["cid"], "ok": False, "why": "<script>x</script>\nfake audit line"})
    r = result(c["cid"])
    check("server: free text in an ack becomes 'failed'", r and r["state"] == "denied" and r["why"] == "failed", r)

    # a token belongs to the session that asked for it
    dash2 = Dashboard(a.host, a.http_port, pin, a.password)
    alive("CTL-01")
    st, p = raw(dash, "POST", "/ctl/prepare", {"id": "CTL-01", "act": "lock"}, H)
    st2, _ = raw(dash2, "POST", "/ctl/confirm", {"token": p["token"]}, H)
    check("server: token used from another session -> 404", st2 == 404, st2)
    st3, c = raw(dash, "POST", "/ctl/confirm", {"token": p["token"]}, H)
    check("server: the real session can still use it", st3 == 200, st3)
    next_ctl(agent("CTL-01"))
    st4, _ = raw(dash2, "GET", "/ctl/result?cid=" + c["cid"], None, {})
    check("server: another session cannot read the result -> 404", st4 == 404, st4)

    # rate limit per computer: 4 per minute
    codes = [send_cmd("CTL-03", "lock")[0] for _ in range(5)]
    check("server: 5th command to one computer in a minute -> 429", codes[:4] == [200] * 4 and codes[4] == 429, codes)
    print("NOTE: the per-session limit (12/min) is not tested separately: the per-computer limit fires first here.")

    print("NOTE: open audit.log and add a screenshot of the 'ctl ...' lines to the report.")
    for ag in agents.values():
        ag.close()

def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="mode", required=True)
    pa = sub.add_parser("agent")
    pa.add_argument("--agent", default=os.path.join(BUILD, "agent"))
    ps = sub.add_parser("server")
    ps.add_argument("--host", default="127.0.0.1")
    ps.add_argument("--port", type=int, default=8080)
    ps.add_argument("--http-port", type=int, default=8081)
    ps.add_argument("--password", required=True)
    ps.add_argument("--pin")
    ps.add_argument("--pin-file")
    ps.add_argument("--join-key")
    ps.add_argument("--join-key-file")
    ps.add_argument("--key-file", default=os.path.join(BUILD, "ctl_tests.keys.json"))
    a = ap.parse_args()
    try:
        (agent_tests if a.mode == "agent" else server_tests)(a)
    except Refused as e:
        sys.exit(str(e))
    bad = [r for r in RESULTS if not r[1]]
    print(f"\n{len(RESULTS) - len(bad)}/{len(RESULTS)} passed")
    sys.exit(1 if bad else 0)

if __name__ == "__main__":
    main()
