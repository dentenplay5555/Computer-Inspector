"""A stand-in for Docker's engine on a unix socket, for tests: the parts of its API the helper uses, with
its chunked answers, log framing and growing counters. It starts and stops nothing real."""
import json, os, re, socketserver, struct, threading, time, urllib.parse
def hexid(n): return f"{n:02x}" * 32
class Engine:
    def __init__(self, path):
        self.lock, self.asked, self.broken = threading.Lock(), [], False
        def c(n, name, image, state, project="", tty=False, ports=(), vol=""):
            return {"Id": hexid(n), "Names": ["/" + name], "Image": image, "ImageID": f"sha256:{hexid(200 + n % 3)}", "State": state, "Status": "Up 2 hours" if state == "running" else "Exited (0) 3 days ago", "Created": 1797000000 + n,
                    "Ports": [{"IP": ip, "PrivatePort": a, "PublicPort": b, "Type": "tcp"} for a, b in ports for ip in ("0.0.0.0", "::")], "Labels": {"com.docker.compose.project": project, "com.docker.compose.service": name} if project else {},
                    "NetworkSettings": {"Networks": {project + "_default" if project else "bridge": {}}}, "Mounts": [{"Type": "volume", "Name": vol}] if vol else [], "tty": tty}
        self.c = [c(1, "school-web-1", "nginx:1.29", "running", "school", ports=((80, 8088),)), c(2, "school-db-1", "postgres:18", "running", "school", vol="school_data"),
                  c(3, "library", "ghcr.io/example/library:เวอร์ชัน", "exited"), c(4, "shell", "alpine", "running", tty=True)]
        me = self; t0 = time.time()
        class H(socketserver.StreamRequestHandler):
            def handle(self):
                line = self.rfile.readline().decode(); 
                while self.rfile.readline().strip(): pass
                if not line: return
                how, url, _ = line.split(" ", 2); u = urllib.parse.urlparse(url); q = dict(urllib.parse.parse_qsl(u.query))
                with me.lock: st, body = me.answer(how, u.path, q, time.time() - t0); me.asked.append((how, url))
                if not isinstance(body, bytes): body = json.dumps(body, ensure_ascii=False).encode()
                self.wfile.write(f"HTTP/1.1 {st} X\r\nContent-Type: application/json\r\n".encode())
                if st == 204: self.wfile.write(b"\r\n"); return
                self.wfile.write(b"Transfer-Encoding: chunked\r\n\r\n")
                for i in range(0, len(body), 777): p = body[i:i + 777]; self.wfile.write(f"{len(p):x}\r\n".encode() + p + b"\r\n")
                self.wfile.write(b"0\r\n\r\n")
        class S(socketserver.ThreadingMixIn, socketserver.UnixStreamServer): daemon_threads = True
        self.path = path; self.s = S(path, H); threading.Thread(target=self.s.serve_forever, daemon=True).start()
    def stop(self): self.s.shutdown(); self.s.server_close(); os.remove(self.path)
    def answer(self, how, p, q, t):
        if self.broken: return 500, {"message": "the engine is not well"}
        if how == "GET" and p == "/containers/json": return 200, [{k: v for k, v in c.items() if k != "tty"} for c in self.c if q.get("all") or c["State"] == "running"]
        if p == "/images/json": return 200, [{"Id": f"sha256:{hexid(200 + i)}", "RepoTags": tg, "Size": 187654321 * (i + 1), "Created": 1790000000} for i, tg in enumerate((["ghcr.io/example/library:เวอร์ชัน"], ["nginx:1.29", "nginx:latest"], ["<none>:<none>"]))]
        if p == "/volumes": return 200, {"Volumes": [{"Name": "school_data", "Driver": "local", "Mountpoint": "/var/lib/docker/volumes/school_data/_data", "Labels": {"com.docker.compose.project": "school"}}, {"Name": "old", "Driver": "local", "Mountpoint": "/x", "Labels": None}]}
        if p == "/networks": return 200, [{"Name": "bridge", "Driver": "bridge", "Scope": "local", "IPAM": {"Config": [{"Subnet": "172.17.0.0/16"}]}}, {"Name": "school_default", "Driver": "bridge", "Scope": "local", "IPAM": {"Config": [{"Subnet": "172.18.0.0/16"}]}}, {"Name": "none", "Driver": "null", "Scope": "local", "IPAM": {"Config": None}}]
        if p == "/version": return 200, {"Version": "29.1.3"}
        m = re.fullmatch(r"/containers/([0-9a-f]+)/(\w+)", p); c = m and next((c for c in self.c if c["Id"] == m[1]), None)
        if not c: return 404, {"message": "No such container"}
        n, what = int(c["Id"][:2], 16), m[2]
        if how == "POST":
            on = what != "stop"; same = what == "start" and c["State"] == "running" or what == "stop" and c["State"] != "running"
            c["State"], c["Status"] = ("running", "Up 1 second") if on else ("exited", "Exited (0) 1 second ago"); return (304 if same else 204), b""
        if what == "json": return 200, {"Id": c["Id"], "Config": {"Tty": c["tty"], "Env": ["PASSWORD=never-shown"]}}
        if what == "stats": # a quarter of one of four cores for the first, and so on
            return 200, {"cpu_stats": {"cpu_usage": {"total_usage": int(t * 1e9 * .25 * n)}, "system_cpu_usage": int(t * 4e9), "online_cpus": 4}, "memory_stats": {"usage": 300 << 20, "limit": 8 << 30, "stats": {"inactive_file": 100 << 20}}, "pids_stats": {"current": 7}, "networks": {"eth0": {"rx_bytes": int(t * 2048), "tx_bytes": int(t * 1024)}}}
        if what == "logs":
            l = [f"2026-12-24T01:00:{i % 60:02d}Z line {i} สวัสดี\n".encode() for i in range(3000)][-int(q.get("tail", 100)):]
            return 200, b"".join(l) if c["tty"] else b"".join(struct.pack(">BxxxI", 1 + i % 2, len(x)) + x for i, x in enumerate(l))
        return 404, {"message": "page not found"}
