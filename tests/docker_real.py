#!/usr/bin/env python3
"""Tests the Docker window's requests with a real engine: makes small containers of its own (ci-real-...), compares what
the server says with what the docker command says, and removes them. Linux; the user needs access to the engine's socket.
Other containers are not touched. Not part of the usual tests: run it by hand."""
import json, subprocess, time
from lab import Lab, until
SOCK = "/run/docker.sock"; P = "ci-real"
def d(*a, ok=True):
    r = subprocess.run(["docker", *a], capture_output=True, text=True); assert r.returncode == 0 or not ok, (a, r.stderr); return r.stdout.strip()
def clean():
    ids = d("ps", "-aq", "--filter", f"label={P}").split()
    if ids: d("rm", "-f", *ids)
    for k in ("network", "volume"):
        n = d(k, "ls", "-q", "--filter", f"label={P}").split()
        if n: d(k, "rm", *n)
had = bool(d("images", "-q", "alpine:3")); clean(); L = Lab("dreal"); check, call = L.check, L.call
D = lambda p="", **k: call("/docker" + p, {"id": "PC-1", **k})
try:
    if not had: d("pull", "-q", "alpine:3")
    d("network", "create", "--label", P, P + "-net"); d("volume", "create", "--label", P, P + "-data")
    run = lambda name, *a: d("run", "-d", "--label", P, "--name", f"{P}-{name}", *a)
    comp = lambda s: ("--label", "com.docker.compose.project=" + P, "--label", "com.docker.compose.service=" + s)
    web = run("web", *comp("web"), "--network", P + "-net", "-p", "127.0.0.1:18088:80", "-v", P + "-data:/data", "-e", "SECRET=never-shown", "alpine:3", "sh", "-c", 'trap "exit 0" TERM; i=0; while [ $i -lt 1500 ]; do i=$((i+1)); echo "line $i สวัสดี"; done; echo oops >&2; while :; do sleep 1 & wait $!; done')
    busy = run("busy", *comp("worker"), "--memory", "64m", "--cpus", "0.5", "alpine:3", "sh", "-c", 'trap "exit 0" TERM; while :; do :; done'); tty = run("tty", "-t", "alpine:3", "sh", "-c", "echo hello from a terminal; sleep 600"); done = run("done", "alpine:3", "sh", "-c", "echo bye; exit 3")
    L.pc("PC-1"); L.helper("PC-1", {"CI_DOCKER_SOCK": SOCK}); check("the engine is found", until(lambda: (L.machine("PC-1") or {}).get("docker"), 40)); time.sleep(1)
    st, r = D(); c = {x["id"]: x for x in r["containers"]}; every = d("ps", "-aq", "--no-trunc").split(); check("the same containers as docker ps", st == 200 and set(c) == set(every), (set(c), every)); check("version", r["version"] == d("version", "-f", "{{.Server.Version}}"), r["version"])
    check("states", [c[i]["state"] for i in (web, busy, tty, done)] == ["running", "running", "running", "exited"] and "(3)" in json.dumps(c[done]), [c[i] for i in (web, done)]); check("grouped by project", {c[i]["project"] for i in (web, busy)} == {P} and (c[web]["service"], c[busy]["service"], c[tty]["project"]) == ("web", "worker", ""), c[web]); check("ports", c[web]["ports"] == ["127.0.0.1:18088:80/tcp"] or c[web]["ports"] == ["18088:80/tcp"], c[web]["ports"])
    img = next(x for x in r["images"] if "alpine:3" in x["tags"]); check("image", img["used"] == 4 and abs(img["size"] / 1e6 - float(d("images", "--format", "{{.Size}}", "alpine:3").rstrip("MB"))) < .1, (img, d("images", "--format", "{{.Size}}", "alpine:3"))); v = next((x for x in r["volumes"] if x["name"] == P + "-data"), None); check("volume", v and v["used"] == 1, v); n = next(x for x in r["networks"] if x["name"] == P + "-net"); check("network", n["used"] == 1 and n["subnets"] == [d("network", "inspect", "-f", "{{range .IPAM.Config}}{{.Subnet}}{{end}}", P + "-net")], n)
    D("/stats"); time.sleep(2); s = {x["id"]: x for x in D("/stats")[1]["list"]}; check("only running ones", set(s) == {web, busy, tty} | set(d("ps", "-q", "--no-trunc").split()), list(s)); check("cpu: half a core", 40 < s[busy]["cpu"] < 60, (s[busy], d("stats", "--no-stream", "--format", "{{.Name}} {{.CPUPerc}} {{.MemUsage}}"))); check("memory and its limit", s[busy]["limit"] == 64 << 20 and 0 < s[busy]["mem"] < 8 << 20, s[busy])
    l = D("/log", container=web, name="x", lines=100)[1]["log"].splitlines(); r = subprocess.run(["docker", "logs", "-t", "--tail", "100", web], capture_output=True, text=True); check("the same log as docker logs", len(l) == 100 and sorted(l) == sorted((r.stdout + r.stderr).splitlines()) and any("สวัสดี" in x for x in l), (l[-3:], r.stdout[-200:], r.stderr)); every = D("/log", container=web, lines=2000)[1]["log"]; check("both kinds of output", "oops" in every and "line 1 สวัสดี" in every); check("log of one with a terminal", "hello from a terminal" in D("/log", container=tty, lines=10)[1]["log"]); check("the environment is not sent", all(b"never-shown" not in (D(p, **k), L.raw)[1] for p, k in (("", {}), ("/log", {"container": web}))))
    state = lambda i: d("inspect", "-f", "{{.State.Status}}", i); begun = lambda i: d("inspect", "-f", "{{.State.StartedAt}}", i)
    for w, want in (("stop", "exited"), ("start", "running")): x = D("/do", container=web, name=P + "-web", what=w); check(w, x[0] == 200 and state(web) == want, (x, state(web)))
    t = begun(web); x = D("/do", container=web, what="restart"); check("restart", x[0] == 200 and state(web) == "running" and begun(web) != t, x); x = D("/do", container=web, what="start"); check("start of one that runs", x[0] == 200, x)
    t = time.time(); x = D("/do", container=tty, what="stop"); check(f"one that does not listen is ended too ({time.time() - t:.0f} s)", x[0] == 200 and state(tty) == "exited", x); d("pause", busy); check("paused", next(x for x in D()[1]["containers"] if x["id"] == busy)["state"] == "paused"); d("unpause", busy); d("rm", "-f", done); check("one that is gone", D("/do", container=done, what="start")[1]["why"] == "unknown container")
    k = call("/keys/add", {"name": "real", "role": "admin", "may": 2, "days": 1, "mine": "test-password"})[1]["token"]; q = lambda n, b=None: call("/api/v1/" + n, b, ck="", headers={"Authorization": "Bearer " + k}); check("through the API", {x["id"] for x in q("containers?id=PC-1")[1]["containers"]} == set(d("ps", "-aq", "--no-trunc").split()) and q("container-stop", {"id": "PC-1", "container": busy})[0] == 403 and state(busy) == "running")
finally:
    try: L.end()
    finally:
        clean()
        if not had: d("rmi", "alpine:3", ok=False)
        print("left behind:", d("ps", "-aq", "--filter", f"label={P}") or "nothing", "| all containers:", d("ps", "-aq") or "none", "| images:", d("images", "-q") or "none")
