#!/usr/bin/env python3
"""Measures the server with many computers: a copy of build/server with n virtual agents.
usage: scale_test.py [n] [port], default 500 8280. It fails when not all are connected, when a snapshot takes longer
than half a second or when the server needs more than half a processor. About half a minute. macOS and Linux.
"""
import http.client, json, os, shutil, subprocess, sys, tempfile, time
R=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0,R+"/tests")
from ciproto import BUILD, TLS
n,port=int((sys.argv+["500"])[1]),int((sys.argv+["","8280"])[2] if len(sys.argv)>2 else 8280); tmp=os.path.realpath(tempfile.mkdtemp(prefix="ci-scale-")); shutil.copy(BUILD+"/server",tmp); os.symlink(R+"/dashboard",tmp+"/dashboard")
subprocess.run([tmp+"/server","--set-password"],input="test-password\ntest-password\n",text=True,capture_output=True)
P=[subprocess.Popen(["sh","-c","ulimit -Sn 256; exec ./server --port %d --http-port %d"%(port,port+1)],cwd=tmp,stdout=open(tmp+"/log","w"),stderr=subprocess.STDOUT)]
ck=""
def call(path,body=None):
    global ck
    c=http.client.HTTPSConnection("127.0.0.1",port+1,context=TLS,timeout=30); c.request("GET" if body is None else "POST",path,None if body is None else json.dumps(body),{"Content-Type":"application/json","Cookie":ck}); r=c.getresponse(); d=r.read(); s=r.getheader("Set-Cookie"); c.close()
    if s: ck=s.split(";")[0]
    return r.status,d
cpu=lambda p: (lambda t: sum(float(x)*60**i for i,x in enumerate(reversed(t.split(":")))))(subprocess.run(["ps","-o","time=","-p",str(p)],capture_output=True,text=True).stdout.strip())
try:
    for _ in range(50):
        try: call("/login",{"password":"test-password","name":"admin"}); break
        except OSError: time.sleep(.2)
    me=json.loads(call("/me")[1]); each=100
    for i in range(0,n,each): P.append(subprocess.Popen([sys.executable,R+"/tests/virtual_agents.py","-n",str(n),"--all-normal","--port",str(port),"--pin",me["pin"],"--join-key",me["join_key"],"--key-file",tmp+"/v.json"],stdout=open(tmp+"/vlog","w"),stderr=subprocess.STDOUT)); break
    t0=time.time(); on=0
    while time.time()-t0<40 and on<n: time.sleep(1); on=sum(m["status"]!="offline" for m in json.loads(call("/snapshot")[1])["machines"])
    up=time.time()-t0; a=cpu(P[0].pid); v=cpu(P[1].pid); t=time.time(); lat=[]; size=0
    while time.time()-t<12:
        q=time.time(); size=len(call("/snapshot")[1]); lat.append((time.time()-q)*1000); time.sleep(max(0,1-(time.time()-q)))
    el=time.time()-t; rss=int(subprocess.run(["ps","-o","rss=","-p",str(P[0].pid)],capture_output=True,text=True).stdout)//1024
    use=100*(cpu(P[0].pid)-a)/el; bad=on<n or max(lat)>500 or use>50
    print(f"n={n} online={on} after {up:.0f}s  server cpu {100*(cpu(P[0].pid)-a)/el:.0f}% (virtual agents {100*(cpu(P[1].pid)-v)/el:.0f}%)  memory {rss} MB  snapshot {size//1024} KB  request median {sorted(lat)[len(lat)//2]:.0f} ms max {max(lat):.0f} ms")
    print("  files:",{f:os.path.getsize(tmp+"/"+f)//1024 for f in os.listdir(tmp) if os.path.isfile(tmp+"/"+f) and f not in("server",)},"KB")
    print("WRONG" if bad else "all good")
finally:
    for p in P: p.terminate()
    for p in P: p.wait()
    shutil.rmtree(tmp,ignore_errors=True)
sys.exit(bad)
