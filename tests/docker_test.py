#!/usr/bin/env python3
"""Tests the Docker window's requests: a copy of build/server, the real build/helper and a stand-in for
Docker's engine (tests/fake_docker.py). Nothing real is started or stopped. macOS and Linux, not as root."""
import os, sys, tempfile, time
from lab import Lab, until
from fake_docker import Engine, hexid
if os.geteuid() == 0: sys.exit("not as root: the helper would look for the real engine")
d = tempfile.mkdtemp(prefix="cid", dir="/tmp"); sock = d + "/s"; L = Lab("docker"); check, call = L.check, L.call; e = None
D = lambda p="", **k: call("/docker" + p, {"id": "PC-1", **k})
try:
    L.pc("PC-1"); L.pc("PC-2"); staff = L.user("it", "staff")
    check("no helper", D()[0] == 409)
    L.helper("PC-1", {"CI_DOCKER_SOCK": sock}); until(lambda: L.machine("PC-1").get("helper"))
    check("no engine: no button, and it says so", L.machine("PC-1")["docker"] is False and D()[1].get("why") == "no docker", D())
    e = Engine(sock); check("found when it starts later", until(lambda: L.machine("PC-1")["docker"], 40)); check("only there", not L.machine("PC-2")["docker"])
    if "--hold" in sys.argv: L.hold(); raise SystemExit
    st, r = D(); c = {x["name"]: x for x in r["containers"]}
    check("containers", st == 200 and set(c) == {"school-web-1", "school-db-1", "library", "shell"} and c["library"]["state"] == "exited", r)
    check("compose project", (c["school-web-1"]["project"], c["school-web-1"]["service"], c["shell"]["project"]) == ("school", "school-web-1", ""), c)
    check("ports once", c["school-web-1"]["ports"] == ["8088:80/tcp"], c["school-web-1"])
    check("images", [(x["tags"], x["used"]) for x in r["images"]][2] == ([], 1) and r["images"][1]["size"] == 375308642, r["images"])
    check("volumes and networks", [(x["name"], x["used"]) for x in r["volumes"]] == [("school_data", 1), ("old", 0)] and [(x["name"], x["used"], x["subnets"]) for x in r["networks"]][1] == ("school_default", 2, ["172.18.0.0/16"]), (r["volumes"], r["networks"]))
    check("version", r["version"] == "29.1.3")
    a = D("/stats")[1]["list"]; time.sleep(1); b = {x["id"]: x for x in D("/stats")[1]["list"]}; w = b[hexid(1)]
    check("the first look has no share yet", "cpu" not in a[0]); check("cpu as docker stats counts it", 20 < w["cpu"] < 30 and 70 < b[hexid(4)].get("cpu", 0) < 130, b)
    check("memory without cached files", w["mem"] == 200 << 20 and w["limit"] == 8 << 30, w); check("network", 1500 < w["rx"] < 2600, w); check("only running ones", len(b) == 3)
    l = D("/log", container=hexid(1), name="school-web-1", lines=50)[1]["log"].splitlines()
    check("log, unpacked", len(l) == 50 and l[-1].endswith("line 2999 สวัสดี") and "\x00" not in "".join(l), l[-1:])
    check("log of one with a terminal", D("/log", container=hexid(4), lines=20)[1]["log"].count("\n") == 20)
    check("the environment is not sent", b"never-shown" not in L.raw)
    for w, s in (("stop", "exited"), ("start", "running"), ("restart", "running"), ("start", "running")):
        r = D("/do", container=hexid(1), name="school-web-1", what=w); check(f"{w}", r[0] == 200 and e.c[0]["State"] == s, r)
    n = len(e.asked)
    for k in ({"container": "../../x", "what": "stop"}, {"container": hexid(1), "what": "kill"}, {"container": hexid(1)[:5], "what": "stop"}): check(f"refused: {k}", D("/do", **k)[0] == 400)
    check("nothing of that reached the engine", len(e.asked) == n)
    check("an unknown one", D("/do", container=hexid(9), what="stop")[1]["why"] == "unknown container")
    check("only administrators", all(call(p, {"id": "PC-1", "container": hexid(1), "what": "stop"}, ck=staff)[0] == 403 for p in ("/docker", "/docker/stats", "/docker/log", "/docker/do")))
    e.broken = True; check("the engine's own error", D()[1]["why"] == "the engine is not well"); e.broken = False
    log = L.audit(); check("log lines", 'container "school-web-1" (010101010101) on PC-1 stopped' in log and log.count("containers on PC-1") == 1 and "unknown container" in log, log[-900:])
    e.stop(); e = None; check("gone again", until(lambda: not L.machine("PC-1")["docker"], 40))
finally:
    if e: e.stop()
    os.rmdir(d); L.end()
