#!/usr/bin/env python3
"""Tests the long-term history: a copy of build/server, a made-up computer and 90 days of made-up history in a file."""
import math, os, struct, sys, time
from lab import Lab, until
N = [(10, 8640), (60, 10080), (300, 25920)]; now = int(time.time())
pc = lambda v: int(v * 100); kb = lambda v: round(math.log2(1 + v) * 2000)
def made(skip_h=2):
    b = bytearray(8 + sum(n for _, n in N) * 24); b[:8] = b"CITREND1"; off = 8
    for s, n in N:
        for i in range(now // s - n + 1, now // s - skip_h * 3600 // s):
            h = time.localtime(i * s); school = h.tm_wday < 5 and 8 <= h.tm_hour < 16
            if school or n == 8640 or n == 10080 and i % 2: c = 30 + 20 * math.sin(i * s / 7200); v = (c, 45, 60 + (i * s - now) / 86400 / 9, 300 + 5 * c, 20); struct.pack_into("<I10H", b, off + i % n * 24, i, *[f(x) for f, x in zip((pc, pc, pc, kb, kb), v)], *[f(x) for f, x in zip((pc, pc, pc, kb, kb), (c * 1.4, 50, v[2], 90000, 60))])
        off += n * 24
    return bytes(b)
L = Lab("trend"); check, call = L.check, L.call; F = L.tmp + "/history/trends/A-01.trend"
def get(r, i="A-01", ck=None): return call(f"/trend?id={i}&r={r}", ck=ck)
try:
    os.makedirs(os.path.dirname(F), exist_ok=True); open(F, "wb").write(made()); a = L.pc("A-01", cpu=40, ram=55); L.pc("A-02")
    if "--hold" in sys.argv: L.hold(); raise SystemExit
    kru = L.user("kru", "teacher")
    for r, pts, step in (("24h", (640, 722), 120), ("7d", (300, 674), 900), ("30d", (100, 721), 3600), ("90d", (150, 721), 10800)):
        s, d = get(r); check(f"{r}: points and step", s == 200 and pts[0] <= len(d["t"]) <= pts[1] and d["step_s"] == step and d["t"] == sorted(d["t"]) and len(d["cpu"]) == len(d["t"]), (len(d["t"]), d.get("step_s")))
        mid = d["cpu"][len(d["t"]) // 3]; check(f"{r}: averages below the highest", 9 <= mid[0] <= 51 and mid[0] <= mid[1] <= 71 and all(x[1] >= x[0] - .1 for x in d["rx"]) and 89000 < max(x[1] for x in d["rx"]) < 91000, (mid, max(x[1] for x in d["rx"])))
    check("how much of the time it was there", .85 < get("24h")[1]["on"] < .95 and .15 < get("90d")[1]["on"] < .3, (get("24h")[1]["on"], get("90d")[1]["on"]))
    time.sleep(12); d = get("1h")[1]; check("the last hour as it was reported", d["step_s"] == 3 and len(d["t"]) >= 10 and d["cpu"][-1] == [40, 40] and d["ram"][-1] == [55, 55], (len(d["t"]), d["cpu"][-1:]))
    check("a new one has only that", len(get("90d", "A-02")[1]["t"]) == 1, get("90d", "A-02"))
    size = os.path.getsize(F); L.restart(); L.admin = L.login("admin", "test-password"); a.stop(); a = L.pc("A-01", cpu=40, ram=55); L.pc("A-02"); d = get("24h")[1]; check("a restart keeps it", d["cpu"][-1][0] == 40 and len(get("90d", "A-02")[1]["t"]) == 1, d["cpu"][-2:]); check("the file does not grow", os.path.getsize(F) == size < 1100000, size)
    check("refused", get("2y")[0] == 400 and get("24h", "no")[0] == 404 and get("24h", "..%2Fx")[0] == 404 and call("/trend?id=A-01")[0] == 400); kru = L.login("kru", "test-password-2"); check("teachers may look", get("24h", ck=kru)[0] == 200 and get("24h", ck="x")[0] == 401)
    a.stop(); r = call("/forget", {"id": "A-01"}); check("a removed computer's history is deleted", r[0] == 200 and until(lambda: not os.path.exists(F)), r)
finally: L.end()
