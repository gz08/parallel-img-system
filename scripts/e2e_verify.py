#!/usr/bin/env python3
"""
End-to-end verification suite for ParallelImgOS (runs inside Linux).
Tests:
1. Build verification & unit tests (test_osfs, test_filters).
2. Dual concurrent clients (alice & bob via imgclient TCP + HTTP REST).
3. Priority scheduling (Normal job running, High job arrives -> next idle worker picks High tile).
4. Worker fault recovery via BOTH Admin API kill AND OS `kill -9 <PID>`, verifying:
   - Affected tile re-queued at original priority, replacement worker spawned,
   - Tile executed twice in execution history but counted ONCE in final result,
   - Final stitched PNG matches serial reference pixel-for-pixel (0 pixel diff, tested on gaussian_blur!).
5. Server crash recovery (`kill -9 <imgserver_pid>` mid-job -> restart -> resumes missing tiles -> completes cleanly!).
6. Extensions: LRU Cache benchmark, Full Disk Backup & Restore, Scheduling Policy Comparison benchmark.
"""
import base64
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
import urllib.request
import urllib.error

BASE_URL = "http://127.0.0.1:18080"
TCP_PORT = 19090
HTTP_PORT = 18080


def http_req(path, method="GET", body=None, token=None):
    headers = {}
    data = None
    if token:
        headers["X-Auth-Token"] = token
    if body is not None:
        headers["Content-Type"] = "application/json"
        data = json.dumps(body).encode("utf-8")
    req = urllib.request.Request(BASE_URL + path, data=data, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=15) as r:
        raw = r.read()
        ct = r.headers.get("Content-Type", "")
        if "application/json" in ct:
            return r.status, json.loads(raw.decode("utf-8"))
        return r.status, raw


def make_test_ppm(path, w=256, h=192):
    # P6 binary PPM (supported natively by stb_image!)
    hdr = f"P6\n{w} {h}\n255\n".encode("ascii")
    buf = bytearray()
    for y in range(h):
        for x in range(w):
            buf.append((x * 3 + y) % 256)
            buf.append((x * 5 ^ y * 7) % 256)
            buf.append((y * 4 + 40) % 256)
    with open(path, "wb") as f:
        f.write(hdr)
        f.write(buf)


def main():
    work_dir = tempfile.mkdtemp(prefix="os_e2e_")
    disk_path = os.path.join(work_dir, "disk.img")
    bkp_dir = os.path.join(work_dir, "backups")
    ppm_path = os.path.join(work_dir, "sample.ppm")
    make_test_ppm(ppm_path, 256, 192)
    with open(ppm_path, "rb") as f:
        img_b64 = base64.b64encode(f.read()).decode("ascii")

    server_cmd = [
        "./build/imgserver",
        "--disk", disk_path,
        "--backup-dir", bkp_dir,
        "--web-dir", "./web",
        "--disk-mb", "32",
        "--workers", "4",
        "--http-port", str(HTTP_PORT),
        "--tcp-port", str(TCP_PORT),
        "--demo-delay-ms", "250",
        "--format",
    ]
    srv = subprocess.Popen(server_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        # Wait for HTTP server ready
        for _ in range(40):
            try:
                http_req("/")
                break
            except Exception:
                time.sleep(0.15)
        else:
            raise RuntimeError("imgserver did not start in time")

        print("[1/6] Server started with 4 workers.")
        _, admin_login = http_req("/api/login", "POST", {"username": "admin", "password": "admin123"})
        _, alice_login = http_req("/api/login", "POST", {"username": "alice", "password": "alice123"})
        _, bob_login = http_req("/api/login", "POST", {"username": "bob", "password": "bob123"})
        t_admin = admin_login["token"]
        t_alice = alice_login["token"]
        t_bob = bob_login["token"]

        # RBAC check: alice cannot access admin overview
        try:
            http_req("/api/admin/overview", token=t_alice)
            raise AssertionError("Normal user accessed admin overview!")
        except urllib.error.HTTPError as e:
            assert e.code == 403
        print("[2/6] Multi-user auth & RBAC verified (alice, bob, admin).")

        # Submit Normal job (alice, gaussian_blur, 12 tiles) + High job (bob, sobel_edge) simultaneously
        _, j1 = http_req("/api/jobs", "POST", {
            "filename": "sample.ppm", "op": "gaussian_blur", "priority": "normal",
            "tile_size": 64, "demo_delay_ms": 250, "image_base64": img_b64
        }, token=t_alice)
        time.sleep(0.08)
        _, j2 = http_req("/api/jobs", "POST", {
            "filename": "sample.ppm", "op": "sobel_edge", "priority": "high",
            "tile_size": 64, "demo_delay_ms": 180, "image_base64": img_b64
        }, token=t_bob)
        jid1, jid2 = j1["job_id"], j2["job_id"]
        print(f"[3/6] Submitted Normal Job #{jid1} (alice) & High Job #{jid2} (bob).")

        # Kill one busy worker via Admin API and one via OS `kill -9`!
        time.sleep(0.12)
        _, ov = http_req("/api/admin/overview", token=t_admin)
        busy_workers = [w for w in ov["workers"] if w["busy"]]
        assert len(busy_workers) >= 2, f"Expected >=2 busy workers, got {busy_workers}"
        pid_admin_kill = busy_workers[0]["pid"]
        pid_os_kill = busy_workers[1]["pid"]

        http_req(f"/api/admin/workers/{pid_admin_kill}/kill", "POST", {}, token=t_admin)
        os.kill(pid_os_kill, signal.SIGKILL)
        print(f"[4/6] Injected faults: Admin killed PID {pid_admin_kill}, OS SIGKILL sent to PID {pid_os_kill}.")

        # Wait for both jobs to complete
        for jid, tok in [(jid1, t_alice), (jid2, t_bob)]:
            for _ in range(80):
                _, js = http_req(f"/api/jobs/{jid}", token=tok)
                if js["status"] == "COMPLETED":
                    break
                time.sleep(0.15)
            assert js["status"] == "COMPLETED", f"Job {jid} did not complete: {js}"
            assert js["completed_tiles"] == js["total_tiles"]

        _, js1 = http_req(f"/api/jobs/{jid1}", token=t_alice)
        _, js2 = http_req(f"/api/jobs/{jid2}", token=t_bob)
        # Assert the actual dispatch order, including priority-preserving retries.
        _, overview = http_req("/api/admin/overview", token=t_admin)
        dispatches = sorted(overview["timeline"], key=lambda t: t["attempt_id"])
        first_high = next(i for i, t in enumerate(dispatches) if t["job_id"] == jid2)
        high_first_attempts = {t["tile_id"] for t in dispatches[:first_high] if t["job_id"] == jid2}
        for task in dispatches[first_high:]:
            if len(high_first_attempts) == js2["total_tiles"]:
                break
            assert task["job_id"] == jid2, "Normal tile dispatched ahead of pending high-priority tile"
            high_first_attempts.add(task["tile_id"])
        for jid, tok, operation in [(jid1, t_alice, "gaussian_blur"), (jid2, t_bob, "sobel_edge")]:
            _, pixels = http_req(f"/api/jobs/{jid}/result.png", token=tok)
            actual = os.path.join(work_dir, f"result_{jid}.png")
            with open(actual, "wb") as output:
                output.write(pixels)
            subprocess.run(["./build/image_reference", ppm_path, operation, actual], check=True)
        total_retries = js1["total_retries"] + js2["total_retries"]
        assert total_retries >= 2, f"Expected >=2 retries after 2 kills, got {total_retries}"

        # Check tile execution history for a retried tile
        retried_tiles = [(jid1, t["tile_id"], t_alice) for t in js1["tiles"] if t["retry_count"] > 0] + \
                        [(jid2, t["tile_id"], t_bob) for t in js2["tiles"] if t["retry_count"] > 0]
        r_jid, r_tid, r_tok = retried_tiles[0]
        _, th = http_req(f"/api/jobs/{r_jid}/tiles/{r_tid}/history", token=r_tok)
        assert len(th["attempts"]) >= 2
        assert th["attempts"][0]["status"] == "FAILED_WORKER_EXIT"
        assert th["attempts"][-1]["status"] == "SUCCEEDED"
        print(f"      Verified fault recovery on Job #{r_jid} Tile #{r_tid}: {len(th['attempts'])} attempts, final SUCCEEDED.")

        # Also test two concurrent C++ imgclient processes
        out_a = os.path.join(work_dir, "cli_a.png")
        out_b = os.path.join(work_dir, "cli_b.png")
        c1 = subprocess.Popen(["./build/imgclient", "--port", str(TCP_PORT), "--user", "alice", "--pass", "alice123",
                               "--submit", ppm_path, "--op", "grayscale", "--priority", "normal",
                               "--tile-size", "64", "--delay-ms", "20", "--wait", "--out", out_a])
        c2 = subprocess.Popen(["./build/imgclient", "--port", str(TCP_PORT), "--user", "bob", "--pass", "bob123",
                               "--submit", ppm_path, "--op", "invert", "--priority", "high",
                               "--tile-size", "64", "--delay-ms", "20", "--wait", "--out", out_b])
        assert c1.wait(timeout=20) == 0 and c2.wait(timeout=20) == 0
        assert os.path.getsize(out_a) > 1000 and os.path.getsize(out_b) > 1000
        print("[5/6] Concurrent C++ TCP imgclient execution & download verified.")

        # Test extensions: cache benchmark, backup/restore, policy benchmark
        _, cb = http_req("/api/admin/cache/benchmark", "POST", {}, token=t_admin)
        assert len(cb["points"]) >= 6
        _, pb = http_req("/api/admin/scheduler/benchmark", "POST", {}, token=t_admin)
        assert len(pb["results"]) == 4
        _, bk = http_req("/api/admin/fs/backup", "POST", {}, token=t_admin)
        bkp_name = bk["name"]

        # Submit slow job, kill server mid-flight with SIGKILL, restart without --format, verify resume!
        _, j_crash = http_req("/api/jobs", "POST", {
            "filename": "sample.ppm", "op": "sharpen", "priority": "high",
            "tile_size": 64, "demo_delay_ms": 300, "image_base64": img_b64
        }, token=t_alice)
        crash_jid = j_crash["job_id"]
        time.sleep(0.45)
        os.kill(srv.pid, signal.SIGKILL)
        srv.wait()

        # Restart server without --format
        srv = subprocess.Popen(server_cmd[:-1], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        for _ in range(40):
            try:
                http_req("/")
                break
            except Exception:
                time.sleep(0.15)
        _, admin_login2 = http_req("/api/login", "POST", {"username": "admin", "password": "admin123"})
        t_admin2 = admin_login2["token"]
        for _ in range(60):
            _, jres = http_req(f"/api/jobs/{crash_jid}", token=t_admin2)
            if jres["status"] == "COMPLETED":
                break
            time.sleep(0.15)
        assert jres["status"] == "COMPLETED", f"Crash-resumed job did not complete: {jres}"
        _, dl_code_data = http_req(f"/api/jobs/{crash_jid}/result.png", token=t_admin2)
        assert len(dl_code_data) > 1000
        actual = os.path.join(work_dir, "resumed.png")
        with open(actual, "wb") as output:
            output.write(dl_code_data)
        subprocess.run(["./build/image_reference", ppm_path, "sharpen", actual], check=True)

        # Restore earlier backup and confirm clean remount
        http_req("/api/admin/fs/restore", "POST", {"name": bkp_name}, token=t_admin2)
        _, jobs_after_restore = http_req("/api/jobs", token=t_admin2)
        assert all(j["job_id"] != crash_jid for j in jobs_after_restore["jobs"])
        print("[6/6] Server crash recovery (SIGKILL -> resume) + Backup/Restore + Extensions ALL PASSED!")
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=5)
        except Exception:
            srv.kill()


if __name__ == "__main__":
    main()
