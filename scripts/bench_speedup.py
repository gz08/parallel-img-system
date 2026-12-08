#!/usr/bin/env python3
"""Measure parallel speedup (1, 2, 4, 8 workers) with demo_delay_ms=0 on a 1024x768 image."""
import base64
import json
import os
import subprocess
import tempfile
import time
import urllib.request


def make_ppm(path, w=1024, h=768):
    hdr = f"P6\n{w} {h}\n255\n".encode("ascii")
    row = bytes((x * 3 + 17) % 256 for x in range(w * 3))
    with open(path, "wb") as f:
        f.write(hdr)
        for _ in range(h):
            f.write(row)


def main():
    d = tempfile.mkdtemp(prefix="speedup_")
    ppm = os.path.join(d, "big.ppm")
    make_ppm(ppm, 1024, 768)
    with open(ppm, "rb") as f:
        b64 = base64.b64encode(f.read()).decode("ascii")

    results = []
    for nw in [1, 2, 4, 8]:
        disk = os.path.join(d, f"disk_{nw}.img")
        srv = subprocess.Popen([
            "./build/imgserver", "--disk", disk, "--disk-mb", "64",
            "--workers", str(nw), "--http-port", "18095", "--tcp-port", "19095",
            "--demo-delay-ms", "0", "--web-dir", "./web", "--format"
        ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(40):
                try:
                    urllib.request.urlopen("http://127.0.0.1:18095/").read()
                    break
                except Exception:
                    time.sleep(0.1)
            req = urllib.request.Request(
                "http://127.0.0.1:18095/api/login",
                data=json.dumps({"username": "admin", "password": "admin123"}).encode(),
                headers={"Content-Type": "application/json"}, method="POST"
            )
            tok = json.loads(urllib.request.urlopen(req).read())["token"]

            t0 = time.perf_counter()
            req2 = urllib.request.Request(
                "http://127.0.0.1:18095/api/jobs",
                data=json.dumps({
                    "filename": "big.ppm", "op": "gaussian_blur", "priority": "high",
                    "tile_size": 128, "demo_delay_ms": 0, "image_base64": b64
                }).encode(),
                headers={"Content-Type": "application/json", "X-Auth-Token": tok}, method="POST"
            )
            jid = json.loads(urllib.request.urlopen(req2).read())["job_id"]
            while True:
                req3 = urllib.request.Request(
                    f"http://127.0.0.1:18095/api/jobs/{jid}",
                    headers={"X-Auth-Token": tok}
                )
                js = json.loads(urllib.request.urlopen(req3).read())
                if js["status"] == "COMPLETED":
                    break
                time.sleep(0.02)
            elapsed_ms = (time.perf_counter() - t0) * 1000.0
            srv_ms = js["completed_ms"] - js["created_ms"]
            results.append({"workers": nw, "e2e_ms": round(elapsed_ms, 1), "server_ms": srv_ms, "tiles": js["total_tiles"]})
            print(f"workers={nw}: e2e={elapsed_ms:.1f}ms server_job={srv_ms}ms tiles={js['total_tiles']}")
        finally:
            srv.terminate()
            srv.wait()
    print("SPEEDUP_JSON=" + json.dumps(results))


if __name__ == "__main__":
    main()
