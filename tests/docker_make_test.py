#!/usr/bin/env python3
"""Tests making and deleting containers, images and Compose projects: a copy of build/server, the real build/helper, and
stand-ins for Docker's engine and `docker compose` (tests/fake_docker.py). Nothing real is made. macOS and Linux, not as root."""
import json, os, shutil, sys, tempfile, time
from lab import Lab, until
from fake_docker import Engine, hexid, fake_compose, compose_calls
if os.geteuid() == 0: sys.exit("not as root: the helper would look for the real engine")
d = tempfile.mkdtemp(prefix="cim", dir="/tmp"); sock = d + "/s"; L = Lab("dmake"); check, call = L.check, L.call; e = Engine(sock); comp = fake_compose(d)
# compose files are kept beside the helper: a copy of it, so that nothing is written into build/
import lab; os.makedirs(d + "/bin"); shutil.copy(os.path.join(lab.BUILD, "helper"), d + "/bin/helper"); lab.BUILD = d + "/bin"
M = lambda kind, **k: call("/docker/make", {"kind": kind, **({} if {"ids", "all", "group"} & set(k) else {"id": "PC-1"}), **k})
J = lambda i: next(x for x in call("/docker/jobs", {})[1]["jobs"] if x["id"] == i)
P = lambda i, pc="PC-1": next(x for x in J(i)["pcs"] if x["id"] == pc)
def wait(r, pc="PC-1", s=25):
    if r[0] != 200: return {"st": f"http {r[0]}", "why": r[1]}
    until(lambda: P(r[1]["job"], pc)["st"] not in ("wait", "run"), s); return P(r[1]["job"], pc)
try:
    L.pc("PC-1"); L.pc("PC-2"); L.pc("PC-3"); staff = L.user("it", "staff")
    env = {"CI_DOCKER_SOCK": sock, "CI_DOCKER_COMPOSE": comp}; h = L.helper("PC-1", env); L.helper("PC-3", {"CI_DOCKER_SOCK": d + "/none", "CI_DOCKER_COMPOSE": comp})
    until(lambda: (L.machine("PC-1") or {}).get("docker") and L.machine("PC-3").get("helper"), 20)
    if "--hold" in sys.argv: L.hold(); raise SystemExit
    r = call("/docker", {"id": "PC-1"})[1]; check("the page knows what is possible", r["make"] and r["compose"] and r["containers"][1]["vols"] == ["school_data"], r["containers"][1])
    b = call("/docker", {"id": "PC-1", "brief": True})[1]; check("only the containers", len(b["containers"]) == 4 and "images" not in b and b["version"], list(b))
    # ---- a container
    x = wait(M("run", image="nginx:1.29", name="web", command='sh -c "echo \'a b\'; sleep 9" x\\ y', env=["PASSWORD=hush-hush", "EMPTY="], ports=["8080:80", "0.0.0.0:5353:53/udp"], volumes=["web-data:/data", "logs:/var/log:ro"], memory=256, cpus="1.5", restart="unless-stopped"))
    m = e.made; H = m["HostConfig"]; check("made and started", x["st"] == "ok" and e.c[-1]["State"] == "running" and "risks" not in x, x)
    check("command", m["Cmd"] == ["sh", "-c", "echo 'a b'; sleep 9", "x y"], m["Cmd"]); check("environment", m["Env"] == ["PASSWORD=hush-hush", "EMPTY="], m)
    check("a port is only for that computer, unless asked", H["PortBindings"] == {"80/tcp": [{"HostIp": "127.0.0.1", "HostPort": "8080"}], "53/udp": [{"HostIp": "", "HostPort": "5353"}]} and set(m["ExposedPorts"]) == {"80/tcp", "53/udp"}, H)
    check("volumes", H["Mounts"] == [{"Type": "volume", "Source": "web-data", "Target": "/data", "ReadOnly": False}, {"Type": "volume", "Source": "logs", "Target": "/var/log", "ReadOnly": True}], H)
    check("limits", H["Memory"] == 256 << 20 and H["NanoCpus"] == 1500000000 and H["RestartPolicy"] == {"Name": "unless-stopped"} and "Privileged" not in H, H)
    check("the image was there", not any("/images/create" in u for _, u in e.asked))
    r = M("run", image="alpine", name="new"); seen = set(); until(lambda: seen.add(P(r[1]["job"]).get("pct")) or P(r[1]["job"])["st"] == "ok", 20); check("downloads the image first, and says how far it is", any(v and 0 < v < 100 for v in seen) and e.made["Image"] == "alpine", seen)
    check("latest, not every version", ("POST", "/images/create?fromImage=alpine&tag=latest") in e.asked, e.asked[-9:])
    check("a name that is taken", "already in use" in wait(M("run", image="nginx:1.29", name="web"))["why"])
    n = len(e.c); x = wait(M("run", image="nginx:1.29", name="taken")); check("does not start: nothing is left", "already allocated" in x["why"] and len(e.c) == n, (x, len(e.c) - n))
    check("ends at once: says so", wait(M("run", image="nginx:1.29", name="short"))["note"] == "ended:3")
    # ---- what needs a yes
    n = len(e.c); x = wait(M("run", image="nginx:1.29", name="root", privileged=True, hostnet=True, volumes=["/etc:/host", "ok-data:/d"])); check("asks first", x["st"] == "ask" and x["risks"] == ["privileged", "host-network", "folder:/etc"] and len(e.c) == n, x)
    x = wait(M("run", image="nginx:1.29", name="root", privileged=True, hostnet=True, volumes=["/etc:/host"], risky=True)); H = e.made["HostConfig"]; check("and does it then", x["st"] == "ok" and H["Privileged"] and H["NetworkMode"] == "host" and H["Mounts"][0]["Type"] == "bind", x)
    # ---- images
    check("download", wait(M("pull", image="redis:8"))["st"] == "ok"); check("one that is not there", "access denied" in wait(M("pull", image="gone/x"))["why"]); check("fails on the way", wait(M("pull", image="broken/x"))["why"] == "no space left on device")
    I = lambda i: call("/docker/image/delete", {"id": "PC-1", "image": i}); check("delete", I("redis:8")[0] == 200); check("one in use stays", "is using it" in I("nginx:1.29")[1]["why"]); check("no way out of the path", I("../containers/x")[1]["why"] == "unknown image")
    # ---- deleting containers
    R = lambda i, **k: call("/docker/do", {"id": "PC-1", "container": i, "what": "remove", **k}); web = next(c for c in e.c if c["Names"] == ["/web"]); e.gone = []
    check("delete, the data stays", R(hexid(2), name="school-db-1")[0] == 200 and not e.gone and all(c["Id"] != hexid(2) for c in e.c)); check("delete with its data", R(web["Id"], volumes=True)[0] == 200 and e.gone == ["web-data", "logs"], e.gone)
    # ---- compose
    Y = lambda **s: json.dumps({"services": {"web": {"image": "nginx:1.29", **s}}}); calls = lambda: compose_calls(d); folder = d + "/bin/compose/"
    x = wait(M("up", project="shop", yaml=Y(environment={"KEY": "hush-hush"}))); c = calls(); check("a project", x["st"] == "ok" and [("config" in k["a"], "up" in k["a"]) for k in c] == [(True, False), (False, True)] and c[1]["a"][:4] == ["--ansi", "never", "-p", "shop"], (x, [k["a"] for k in c]))
    check("its file is only for the service", c[1]["mode"][-2:] == "00" and c[1]["dir"] == "0o700" or os.stat(folder + "shop").st_mode & 0o77 == 0, c[1]); check("a clean environment", "CI_DOCKER_SOCK" not in c[1]["env"] and c[1]["env"]["DOCKER_HOST"] == "unix://" + sock, c[1]["env"])
    bad = Y(privileged=True, network_mode="host", pid="host", cap_add=["SYS_ADMIN"], devices=[{"source": "/dev/sda", "target": "/dev/sda"}], volumes=[{"type": "bind", "source": "/etc", "target": "/x"}, {"type": "volume", "source": "v", "target": "/v"}, {"type": "bind", "source": os.path.realpath(d) + "/bin/compose/evil/data", "target": "/y"}], ports=[{"target": 80, "published": "8090"}, {"target": 81, "published": "8091", "host_ip": "127.0.0.1"}])
    n = len(calls()); x = wait(M("up", project="evil", yaml=bad)); want = ["privileged", "host-network", "host-pid", "cap:SYS_ADMIN", "device:/dev/sda", "folder:/etc", "port:8090"]
    check("asks about each risk, and not about the rest", x["st"] == "ask" and x["risks"] == want, x); check("nothing was started or kept", len(calls()) == n + 1 and not os.path.exists(folder + "evil"), os.listdir(folder)); check("with a yes", wait(M("up", project="evil", yaml=bad, risky=True))["st"] == "ok")
    x = wait(M("up", project="odd", yaml=json.dumps({"services": {"a": {"provider": {"type": "evil"}, "build": {"context": "/root"}}}, "secrets": {"s": {"file": "/etc/shadow"}}, "volumes": {"v": {"driver_opts": {"device": "/home"}}}}))); check("the less known ways too", x.get("risks") == ["provider:evil", "folder:/root", "folder:/etc/shadow", "folder:/home"], x)
    check("a project that was made elsewhere", wait(M("up", project="school", yaml=Y())).get("risks") == ["project:school"]); check("a file with a mistake", "yaml: line 1" in wait(M("up", project="typo", yaml="{"))["why"] and not os.path.exists(folder + "typo")); x = wait(M("up", project="busy", yaml=json.dumps({"services": {}, "fail": 1}))); check("does not start", "already allocated" in x["why"], x)
    check("down", wait(M("down", project="shop"))["st"] == "ok" and calls()[-1]["a"][-1] == "down" and not os.path.exists(folder + "shop"), calls()[-1]["a"]); check("one made elsewhere, with its data", wait(M("down", project="school", volumes=True))["st"] == "ok" and calls()[-1]["a"] == ["--ansi", "never", "-p", "school", "down", "-v"], calls()[-1]["a"])
    # ---- many computers
    x = M("run", image="nginx:1.29", name="many", ids=["PC-1", "PC-2", "PC-3"]); check("each for itself", x[1]["computers"] == 1 and wait(x)["st"] == "ok" and P(x[1]["job"], "PC-2")["why"] == "offline" and P(x[1]["job"], "PC-3")["why"] == "no docker", J(x[1]["job"])); x = M("pull", image="busybox", all=True); check("the whole room: the ones with docker", [p["id"] for p in J(x[1]["job"])["pcs"]] == ["PC-1"], x); wait(x)
    # ---- refused before anything is sent
    n = len(e.asked)
    for k in ({"image": "a b"}, {"image": "../x"}, {"image": "-x"}, {"image": "x", "name": "a/b"}, {"image": "x", "ports": ["80"]}, {"image": "x", "ports": ["70000:80"]}, {"image": "x", "ports": ["10.0.0.1:80:80"]}, {"image": "x", "env": ["NOVALUE"]}, {"image": "x", "env": "A=1"}, {"image": "x", "volumes": ["../x:/d"]}, {"image": "x", "volumes": ["data"]}, {"image": "x", "memory": 1}, {"image": "x", "cpus": "many"}, {"image": "x", "restart": "maybe"}, {"image": "x", "command": 'sh "'}):
        check(f"refused: {k}", M("run", **k)[0] == 400)
    for k in ({"project": "A b", "yaml": "x"}, {"project": "../x", "yaml": "x"}, {"project": "ok", "yaml": " "}): check(f"refused: {k}", M("up", **k)[0] == 400)
    check("nothing of that reached the engine", len(e.asked) == n); check("only administrators", all(call(p, {"id": "PC-1", "kind": "pull", "image": "x"}, ck=staff)[0] == 403 for p in ("/docker/make", "/docker/jobs", "/docker/jobs/stop", "/docker/image/delete")))
    # ---- the api
    k = call("/keys/add", {"name": "real", "role": "admin", "may": 3, "days": 1, "mine": "test-password"})[1]["token"]; k2 = call("/keys/add", {"name": "less", "role": "admin", "may": 2, "days": 1, "mine": "test-password"})[1]["token"]; q = lambda n, b=None, t=k: call("/api/v1/" + n, b, ck="", headers={"Authorization": "Bearer " + t})
    r = q("container-create", {"ids": ["PC-1"], "image": "nginx:1.29", "name": "by-key", "ports": ["8099:80"]}); check("through the api", wait(r)["st"] == "ok" and any(x["id"] == r[1]["job"] for x in q("docker-jobs")[1]["jobs"]), r); check("a key that may not", q("container-create", {"ids": ["PC-1"], "image": "x"}, k2)[0] == 403)
    # ---- the helper goes away in the middle
    r = M("pull", image="slow/x"); until(lambda: P(r[1]["job"])["st"] == "run"); time.sleep(.6); h.kill(); h.wait(); until(lambda: not L.machine("PC-1").get("helper"), 20); L.helper("PC-1", env); x = wait(r, s=30); check("a helper that was restarted", x["st"] == "fail" and x["why"] == "the helper was restarted", x)
    a = L.audit(); everything = a + L.log() + json.dumps(call("/docker/jobs", {})[1]) + json.dumps(L.snap()); check("no password anywhere", "hush-hush" not in everything)
    check("log lines", all(w in a for w in ('container "web" from nginx:1.29 created on PC-1', "(allowed: privileged, host-network, folder:/etc)", "image redis:8 downloaded on PC-1", "image redis:8 on PC-1 deleted", "Compose project shop started on PC-1", "Compose project school taken down with its volumes on PC-1", "deleted with its volumes")), a[-3000:])
finally:
    e.stop(); L.end(); shutil.rmtree(d, ignore_errors=True)
