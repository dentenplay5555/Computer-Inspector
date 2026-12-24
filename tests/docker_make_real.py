#!/usr/bin/env python3
"""Makes real containers, images and a Compose project through the server and removes them all: ci-make-..., on ports 18090-18093.
Linux; the user needs access to the engine's socket. `docker compose` is taken from Docker's own image when it is not installed.
Other containers are not touched. Not part of the usual tests: run it by hand."""
import json, os, shutil, subprocess, sys, tempfile, time, urllib.request
import lab; from lab import Lab, until
SOCK = "/run/docker.sock"; P = "ci-make"; IMG = "nginx:1.29-alpine"
def d(*a, ok=True):
    r = subprocess.run(["docker", *a], capture_output=True, text=True); assert r.returncode == 0 or not ok, (a, r.stderr); return r.stdout.strip()
images = lambda: set(d("images", "--format", "{{.Repository}}:{{.Tag}}").split()); had = images()
if any(n.startswith(P) for n in d("ps", "-a", "--format", "{{.Names}}").split()): sys.exit("there are ci-make containers already")
tmp = tempfile.mkdtemp(prefix="cimr"); comp = next((p for p in ("/usr/lib/docker/cli-plugins/docker-compose", "/usr/bin/docker-compose") if os.path.exists(p)), "")
if not comp:
    d("pull", "-q", "docker:cli"); d("create", "--name", P + "-cli", "docker:cli"); comp = tmp + "/docker-compose"
    d("cp", P + "-cli:/usr/local/libexec/docker/cli-plugins/docker-compose", comp); d("rm", P + "-cli")
os.makedirs(tmp + "/bin"); shutil.copy(lab.BUILD + "/helper", tmp + "/bin/helper"); lab.BUILD = tmp + "/bin"          # compose files are kept beside it
L = None
try:
    lab.BUILD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build"); L = Lab("dmr"); lab.BUILD = tmp + "/bin"; check, call = L.check, L.call
    M = lambda kind, **k: call("/docker/make", {"kind": kind, "id": "PC-1", **k}); P1 = lambda i: next(x for x in call("/docker/jobs", {})[1]["jobs"] if x["id"] == i)["pcs"][0]; seen = set()
    def wait(r, s=120):
        if r[0] != 200: return {"st": f"http {r[0]}", "why": r[1]}
        until(lambda: seen.add(P1(r[1]["job"]).get("pct")) or P1(r[1]["job"])["st"] not in ("wait", "run"), s); return P1(r[1]["job"])
    def web(port, host="127.0.0.1"):
        try: return urllib.request.urlopen(f"http://{host}:{port}/", timeout=3).read().decode()
        except OSError as e: return f"no: {e}"
    ins = lambda n, f: d("inspect", "-f", f, n)
    L.pc("PC-1"); L.helper("PC-1", {"CI_DOCKER_SOCK": SOCK, "CI_DOCKER_COMPOSE": comp}); check("the engine is found", until(lambda: (L.machine("PC-1") or {}).get("docker"), 40))
    x = wait(M("pull", image=IMG)); check("a real download, with how far it is", x["st"] == "ok" and IMG in images() and (IMG in had or any(v and v < 100 for v in seen)), (x, sorted(v for v in seen if v is not None)))
    check("one that is not there", wait(M("pull", image="nginx:no-such-tag-ci"))["st"] == "fail", "")
    x = wait(M("run", image=IMG, name=P + "-web", ports=["18090:80"], volumes=[P + "-data:/data"], env=["CI_SECRET=hush-hush"], memory=64, cpus="0.5", restart="unless-stopped")); time.sleep(1); check("a web server", x["st"] == "ok" and "Welcome to nginx" in web(18090), (x, web(18090)))
    ip = subprocess.run(["ip", "-4", "route", "get", "1.1.1.1"], capture_output=True, text=True).stdout.split(" src ")[-1].split()[0]
    check("only this computer reaches it", web(18090, ip).startswith("no:"), ip); check("limits and restart", ins(P + "-web", "{{.HostConfig.Memory}} {{.HostConfig.NanoCpus}} {{.HostConfig.RestartPolicy.Name}}") == "67108864 500000000 unless-stopped"); check("the environment arrived", "CI_SECRET=hush-hush" in ins(P + "-web", "{{json .Config.Env}}"))
    x = wait(M("run", image=IMG, name=P + "-open", ports=["0.0.0.0:18091:80"])); time.sleep(1); check("open to the network when asked", x["st"] == "ok" and "Welcome" in web(18091, ip), x)
    x = wait(M("run", image=IMG, name=P + "-twice", ports=["18090:80"])); check("a port that is taken: nothing is left", x["st"] == "fail" and P + "-twice" not in d("ps", "-a", "--format", "{{.Names}}").split(), x)
    x = wait(M("run", image=IMG, name=P + "-short", command='sh -c "echo bye; exit 3"')); check("ends at once", x.get("note") == "ended:3", x)
    x = wait(M("run", image=IMG, name=P + "-dir", volumes=["/etc:/host:ro"])); check("a folder needs a yes", x["st"] == "ask" and x["risks"] == ["folder:/etc"], x)
    # ---- compose, as people write it
    y = f"""services:
  web:
    image: {IMG}
    ports: ["127.0.0.1:18092:80"]
    volumes: ["html:/usr/share/nginx/html"]
    environment:
      CI_SECRET: hush-hush
    depends_on: [app]
  app:
    image: {IMG}
    command: ["sh", "-c", "trap 'exit 0' TERM; while :; do sleep 1; done"]
volumes:
  html:
"""
    x = wait(M("up", project=P + "-shop", yaml=y)); time.sleep(1); check("a compose project", x["st"] == "ok" and "Welcome" in web(18092), (x, web(18092)))
    c = [k for k in call("/docker", {"id": "PC-1"})[1]["containers"] if k["project"] == P + "-shop"]; check("grouped as a project", sorted(k["service"] for k in c) == ["app", "web"], c)
    x = wait(M("up", project=P + "-shop", yaml=y.replace("127.0.0.1:18092", "18093"))); check("a port for the network needs a yes, and the project goes on meanwhile", x["st"] == "ask" and x["risks"] == ["port:18093"] and "Welcome" in web(18092), x)
    x = wait(M("up", project=P + "-shop", yaml=y.replace("127.0.0.1:18092", "18093"), risky=True)); time.sleep(1); check("changed to the new file", x["st"] == "ok" and "Welcome" in web(18093, ip) and web(18092).startswith("no:"), (x, web(18093, ip)))
    x = wait(M("up", project=P + "-bad", yaml="services:\n  web:\n    imagee: x\n")); check("a mistake in the file is explained", x["st"] == "fail" and "imagee" in x["why"], x); x = wait(M("up", project=P + "-priv", yaml=f"services:\n  a:\n    image: {IMG}\n    privileged: true\n    pid: host\n    volumes: ['/var/run/docker.sock:/s', './mine:/m']\n")); check("risks in a real file", x["st"] == "ask" and x["risks"] == ["privileged", "host-pid", "folder:/var/run/docker.sock"], x)
    vols = lambda: [v for v in d("volume", "ls", "-q").split() if v.startswith(P)]
    x = wait(M("down", project=P + "-shop")); check("taken down, the data stays", x["st"] == "ok" and not d("ps", "-aq", "--filter", f"label=com.docker.compose.project={P}-shop") and f"{P}-shop_html" in vols(), (x, vols())); wait(M("up", project=P + "-shop", yaml=y)); x = wait(M("down", project=P + "-shop", volumes=True)); check("and with its data", x["st"] == "ok" and f"{P}-shop_html" not in vols(), (x, vols()))
    # ---- deleting
    R = lambda n, **k: call("/docker/do", {"id": "PC-1", "container": ins(n, "{{.Id}}"), "name": n, "what": "remove", **k}); check("the image is in use", "conflict" in call("/docker/image/delete", {"id": "PC-1", "image": IMG})[1].get("why", "")); check("delete one that runs, with its data", R(P + "-web", volumes=True)[0] == 200 and P + "-data" not in vols() and web(18090).startswith("no:"), vols()); check("delete", all(R(P + n)[0] == 200 for n in ("-open", "-short")))
    if IMG not in had: check("delete the image", call("/docker/image/delete", {"id": "PC-1", "image": IMG})[0] == 200 and IMG not in images())
    check("no password in the logs", "hush-hush" not in L.audit() + L.log())
finally:
    try:
        if L: L.end()
    finally:
        ids = [i.split()[0] for i in d("ps", "-a", "--format", "{{.ID}} {{.Names}}").splitlines() if i.split()[1].startswith(P)]
        if ids: d("rm", "-f", *ids)
        for k in ("network", "volume"):
            n = [x for x in d(k, "ls", "--format", "{{.Name}}").split() if x.startswith(P)]
            if n: d(k, "rm", *n)
        for i in images() - had: d("rmi", i, ok=False)
        shutil.rmtree(tmp, ignore_errors=True); print("left behind:", d("ps", "-aq") or "no containers", "|", " ".join(images() - had) or "no images", "|", " ".join(v for v in d("volume", "ls", "-q").split() if v.startswith(P)) or "no volumes")
