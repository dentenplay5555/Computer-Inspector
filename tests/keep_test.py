#!/usr/bin/env python3
"""Tests that computers stay known over a restart of the server, removing them for good, and bans: a copy of
build/server with made-up agents. macOS and Linux. Needs ports 8080 and 8081 free (CI_PORT=8280: 8280 and 8281)."""
import json, os, sys, time
from lab import Lab, PC, until
L = Lab("keep"); check, call = L.check, L.call
mac = lambda n: f"02:00:00:00:00:{n:02x}"; ids = lambda: {m["id"] for m in L.snap()["machines"]}; gone = lambda: {x["id"] for x in L.snap()["removed"]}
def leave(*a):
    for i in a: L.pcs.pop(i).stop()
def come(i, m, wait=6):                       # does it get in, and is it listed?
    try: p = L.pcs[i] = PC(L, i, head={"mac": m})
    except Exception: return False
    ok = until(lambda: (L.machine(i) or {}).get("status") == "ok", wait)
    if not ok: leave(i)
    return ok
bans = lambda ck=None: call("/bans", ck=ck)[1]["bans"]
try:
    staff, kru = L.user("it", "staff"), L.user("kru", "teacher")
    for n in (1, 2, 3, 4): L.pc(f"A-0{n}", head={"mac": mac(n), "cpu_model": "Test CPU"})
    if "--hold" in sys.argv:
        for i in ("A-03", "A-04"): call("/forget", {"id": i})
        call("/ban", {"id": "A-04"}); L.hold(); raise SystemExit
    check("four computers", until(lambda: len(ids()) == 4)); leave("A-01", "A-02", "A-03", "A-04"); time.sleep(1)
    L.restart(); L.admin = L.login("admin", "test-password"); staff, kru = L.login("it", "test-password-2"), L.login("kru", "test-password-2")
    m = L.machine("A-01") or {}; check("known after a restart, as offline", ids() == {"A-01", "A-02", "A-03", "A-04"} and m["status"] == "offline" and (m["cpu_model"], m["os"], m["cores"]) == ("Test CPU", "linux", 4) and 25000 < m["age"] < 120000, m)
    check("they can be woken", until(lambda: L.machine("A-01")["wake"] is True) and "A-01" in L.snap()["asleep"])
    time.sleep(6); check("no alert because of them", L.snap()["alerts"] == [] and "connection lost" not in L.audit(), L.snap()["alerts"])
    check("back, without a word", come("A-01", mac(1)) and "connected again" not in L.audit())
    leave("A-01"); L.srv.kill(); L.srv.wait(); L.start(); L.admin = L.login("admin", "test-password"); staff, kru = L.login("it", "test-password-2"), L.login("kru", "test-password-2"); check("also when the server was not ended properly", len(ids()) == 4)
    # removing, adding back, for good
    call("/forget", {"id": "A-02"}); check("removed", until(lambda: gone() == {"A-02"} and "A-02" not in ids())); L.restart(); L.admin = L.login("admin", "test-password"); staff, kru = L.login("it", "test-password-2"), L.login("kru", "test-password-2")
    x = next(x for x in L.snap()["removed"]); check("still removed after a restart, with the time", x["id"] == "A-02" and x["at"] > 0, x); check("added back: there at once", call("/restore", {"id": "A-02"})[0] == 200 and until(lambda: "A-02" in ids() and gone() == set()))
    check("for good needs it removed first", call("/forget/forever", {"id": "A-02"})[0] == 404 and call("/ban", {"id": "A-02"})[0] == 404)
    call("/group", {"id": "", "name": "G", "ids": ["A-01", "A-02"]}); call("/meta", {"id": "A-02", "name": "Two", "desc": ""}); call("/forget", {"id": "A-02"})
    check("teachers may not", call("/forget/forever", {"id": "A-02"}, ck=kru)[0] == 403); check("IT staff may", call("/forget/forever", {"id": "A-02"}, ck=staff)[0] == 200 and until(lambda: gone() == set() and "A-02" not in ids() and L.snap()["groups"][0]["ids"] == ["A-01"]))
    L.restart(); L.admin = L.login("admin", "test-password"); staff, kru = L.login("it", "test-password-2"), L.login("kru", "test-password-2"); check("gone after a restart too", "A-02" not in ids() | gone()); check("it may come back by itself", come("A-02", mac(2)) and L.machine("A-02")["name"] == "")
    # bans. every made-up computer comes from this one, whose own address is never banned
    call("/forget", {"id": "A-02"}); check("only administrators ban", call("/ban", {"id": "A-02"}, ck=staff)[0] == 403 and call("/bans", ck=staff)[0] == 403)
    n0 = len(L.log()); s, r = call("/ban", {"id": "A-02"}); check("banned, without this computer's address", s == 200 and r["ip"] == "" and r["macs"] == [mac(2)], r); check("on no list", until(lambda: "A-02" not in ids() | gone()))
    check("the open connection is ended", until(lambda: "agent disconnected" in L.log()[n0:], 5)); leave("A-02")
    check("refused by its name, with another card", not come("A-02", mac(9), 3)); check("refused by its card, with another name", not come("NEW", mac(2), 3) and "NEW" not in ids()); check("the others get in", come("A-03", mac(3)))
    b = bans()[0]; check("the list of bans", b["id"] == "A-02" and b["by"] == "admin" and b["tried"] > 0, b); check("tries are in the log once", L.audit().count("banned computer refused") == 1)
    L.restart(); L.admin = L.login("admin", "test-password"); staff, kru = L.login("it", "test-password-2"), L.login("kru", "test-password-2"); leave("A-03"); check("kept over a restart", len(bans()) == 1 and not come("A-02", mac(2), 3))
    # an address: put into the file, as this computer's own is refused
    L.srv.terminate(); L.srv.wait(); f = L.tmp + "/machines.json"; d = json.load(open(f)); d["bans"].append({"key": "ab", "id": "ZZ", "name": "", "ip": "127.0.0.1", "macs": [], "by": "admin", "at": 1, "tried": 0}); json.dump(d, open(f, "w")); L.start(); L.admin = L.login("admin", "test-password"); staff = L.login("it", "test-password-2")
    check("refused by its address", not come("A-03", mac(3), 3)); check("the dashboard is not", call("/me")[0] == 200); check("only administrators lift", call("/unban", {"key": "ab"}, ck=staff)[0] == 403 and len(bans()) == 2)
    # a key of an administrator can do neither
    s, k = call("/keys/add", {"name": "k", "role": "admin", "may": 3, "days": 1, "mine": "test-password"}); t = next((v for v in k.values() if str(v).startswith("ci_")), ""); check("an administrator's key", bool(t), k)
    h = {"Authorization": "Bearer " + str(t), "Cookie": ""}; check("not with a key", all(call("/api/v1" + p, {"key": "ab"}, ck="", headers=h)[0] in (401, 403, 404) for p in ("/unban", "/ban")) and call("/unban", {"key": "ab"}, ck="", headers=h)[0] in (401, 403) and len(bans()) == 2)
    check("lifted", call("/unban", {"key": "ab"})[0] == 200 and call("/unban", {"key": "ab"})[0] == 404 and come("A-03", mac(3))); call("/unban", {"key": b["key"]}); check("and the other: it is back with the same key", come("A-02", mac(2)) and bans() == [])
finally: L.end()
