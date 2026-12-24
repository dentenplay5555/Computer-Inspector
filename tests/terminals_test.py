#!/usr/bin/env python3
"""Tests terminals that go on without a browser: a copy of build/server and the real build/helper, which
runs as whoever starts this. macOS and Linux."""
import json, os, pwd, subprocess, sys, time
from lab import Lab, WS, until
L = Lab("terms"); check, call = L.check, L.call; ME = pwd.getpwuid(os.getuid()).pw_name
class Term:
    def __init__(self, ck=None):
        self.ws = WS("127.0.0.1", L.http, "/terminal?id=PC-1", L.pin, headers=f"Cookie: {ck or L.admin}\r\nOrigin: https://127.0.0.1:{L.http}\r\n"); self.ws.binary = True; self.out = b""; self.msgs = []; self.got(lambda: self.msg("accounts"))
    def step(self):
        try: m = self.ws.recv(.3)
        except (ConnectionError, OSError): return False
        if isinstance(m, bytes): self.out += m; self.say(type="ack", n=len(m))
        elif m: self.msgs.append(json.loads(m))
        return True
    def say(self, **o): self.ws.send(json.dumps(o))
    def got(self, f, s=10):
        end = time.time() + s
        while time.time() < end:
            if f(): return True
            if not self.step(): return bool(f())
        return False
    def msg(self, k): return next((m for m in self.msgs if m["type"] == k), None)
    def open(self): self.say(type="open", account=ME, cols=100, rows=30); self.got(lambda: self.msg("on")); self.s = self.msg("on")["s"]; return self
    def attach(self, s): self.say(type="attach", s=s, cols=90, rows=25); self.got(lambda: self.msg("on") or self.msg("end")); self.s = s; return self
    def run(self, c, want, s=10): self.ws.send_bin(c.encode() + b"\r"); return self.got(lambda: want in self.out, s)
def T(p="", ck=None, **k): return call("/terminals" + p, {"id": "PC-1", **k}, ck=ck)
def lst(): return {x["s"]: x for x in T()[1]["list"]}
try:
    L.pc("PC-1"); staff, bob = L.user("it", "staff"), L.user("bob", "admin"); h = L.helper("PC-1"); until(lambda: L.machine("PC-1").get("helper"))
    if "--hold" in sys.argv:
        b = Term(bob).open(); b.run("echo of bob", b"of bob"); b.ws.close(); L.hold(); raise SystemExit
    t = Term().open(); s = t.s; check("the server says they go on", t.msg("accounts")["keep"] is True)
    mark = f"ci-goes-on-{os.getpid()}"; t.run(f"echo be''fore; sh -c 'sleep 2; echo la\"\"ter; sleep 200; : {mark}' &", b"before")
    alive = lambda: subprocess.run(["pgrep", "-f", mark], capture_output=True).returncode == 0
    t.ws.close(); time.sleep(3); x = lst().get(s, {})
    check("closing the window leaves it running", alive() and x.get("over") is False and x.get("seen") is False and x.get("by") == "admin" and x.get("account") == ME, x)
    t = Term().attach(s); check("back to it: what was printed before and while away", t.got(lambda: b"before" in t.out and b"later" in t.out), t.out[-300:])
    check("told how much is from before", 0 < t.msg("on")["replay"] <= len(t.out), t.msg("on")); check("the same shell goes on, with the new size", t.run("stty size", b"25 90"))
    u = Term().attach(s); check("a second window takes it over", t.got(lambda: t.msg("end")) and t.msg("end")["why"] == "opened in another window" and u.run("echo se''cond", b"second"))
    check("a name", T("/name", s=s, name="นับหนังสือ")[0] == 200 and lst()[s]["name"] == "นับหนังสือ"); check("no long or odd name", T("/name", s=s, name="x" * 41)[0] == 400 and T("/name", s=s, name="a\nb")[0] == 400)
    b = Term(bob).attach(s); check("another administrator cannot get into it", b.msg("end") and b.msg("end")["why"] == "opened by someone else" and not b.out, b.msgs)
    check("nor read or rename it", T("/output", ck=bob, s=s)[1]["why"] == "opened by someone else" == T("/name", ck=bob, s=s, name="x")[1]["why"])
    check("staff has none of it", all(T(p, ck=staff, s=s)[0] == 403 for p in ("", "/name", "/end", "/output")))
    o = T("/output", s=s)[1]; check("the output", "before" in o["log"] and "second" in o["log"] and o["cut"] is False)
    two = Term().open(); two.run("echo tw''o", b"two"); check("several at once", len([x for x in lst().values() if not x["over"]]) == 2)
    # a program with the whole screen is drawn again
    two.run("printf '\\033[?1049h'; echo al''t", b"alt"); q = two.s; two.ws.close(); time.sleep(.3); two = Term().attach(q); check("(the other screen is in the replay)", two.got(lambda: b"\x1b[?1049h" in two.out))
    two.run("printf '\\033[?1049l'", b"l"); two.out = b""
    # much output while nobody looks: the end is kept, and nothing waits for a reader
    two.ws.send_bin(b"seq 1 400000; echo do''ne\r"); time.sleep(.3); two.ws.close(); check("a long run ends by itself", until(lambda: "done" in T("/output", s=q)[1]["log"][-3000:], 25)); o = T("/output", s=q)[1]
    check("only the end is kept", o["cut"] and 1024 * 1024 <= len(o["log"]) <= 1400000, len(o["log"])); two = Term().attach(q); check("and shown from the start of a line", two.got(lambda: b"done" in two.out[-3000:], 20) and two.out.split(b"\r\n")[0].isdigit(), two.out[:40])
    # the server goes away and comes back
    L.restart(); L.admin = L.login("admin", "test-password"); L.pcs["PC-1"].stop(); L.pc("PC-1"); check("a restart of the server changes nothing", until(lambda: L.machine("PC-1").get("helper"), 25) and until(lambda: s in lst()) and alive() and not lst()[s]["over"])
    t = Term().attach(s); check("back again", t.run("echo th''ird", b"third")); t.ws.send_bin(b"exit\r"); time.sleep(.5); t.ws.send_bin(b"exit\r"); t.got(lambda: t.msg("end")); check("it ends with its shell", t.msg("end")["why"] == "" and lst()[s]["over"], t.msgs)
    t = Term().attach(s); check("one that is over can still be read", t.msg("on") and t.msg("on").get("over") and t.got(lambda: t.msg("end")) and b"third" in t.out, t.msgs)
    check("and be taken off the list", T("/end", s=s)[0] == 200 and s not in lst())
    bob = L.login("bob", "test-password-2"); m2 = mark + "b"; two = Term().attach(q); two.run(f"sh -c 'echo up; sleep 300; : {m2}'", b"up\r"); alive2 = lambda: subprocess.run(["pgrep", "-f", m2], capture_output=True).returncode == 0
    check("any administrator can end one", alive2() and T("/end", ck=bob, s=q)[0] == 200 and until(lambda: not alive2()) and two.got(lambda: two.msg("end")) and two.msg("end")["why"] == "ended by bob", two.msgs)
    v = [Term().open() for _ in range(8)]; check("eight at once", all(x.msg("on") for x in v)); [x.ws.close() for x in v]; time.sleep(.5)
    n = Term(); n.say(type="open", account=ME, cols=80, rows=24); check("not nine", n.got(lambda: n.msg("end")) and "too many" in n.msg("end")["why"], n.msgs)
    m3 = mark + "c"; w = Term().attach(v[0].s); w.run(f"sh -c 'echo up; sleep 300; : {m3}'", b"up\r"); h.terminate(); h.wait(12); check("the helper's end is theirs", until(lambda: subprocess.run(["pgrep", "-f", m3], capture_output=True).returncode != 0, 5))
    a = L.audit(); check("log lines", f"terminal start PC-1, back to terminal {s[:6]}" in a and "it keeps running" in a and f"bob (127.0.0.1)  terminal {q[:6]} on PC-1 ended" in a and "stty" not in a, a[-900:])
finally:
    subprocess.run(["pkill", "-f", f"ci-goes-on-{os.getpid()}"]); L.end()
