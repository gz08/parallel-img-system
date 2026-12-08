#!/usr/bin/env python3
"""Linux integration regressions for worker lifecycle and persisted progress."""
import base64
import json
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time
import urllib.request
import urllib.error


class Server:
    def __init__(self, directory):
        self.directory = Path(directory)
        self.url = "http://127.0.0.1:18081"
        self.proc = None

    def start(self):
        self.log = open(self.directory / "server.log", "a")
        self.proc = subprocess.Popen([
            "./build/imgserver", "--disk", str(self.directory / "disk.img"),
            "--backup-dir", str(self.directory / "backups"), "--disk-mb", "16",
            "--http-port", "18081", "--tcp-port", "19091", "--workers", "4",
            "--cache-blocks", "4096", "--demo-delay-ms", "150",
        ], stdout=self.log, stderr=subprocess.STDOUT, start_new_session=True)
        self.until(lambda: self.request("/"), 10)
        self.token = self.request("/api/login", {"username": "admin", "password": "admin123"})["token"]

    def request(self, path, body=None):
        headers = {}
        if hasattr(self, "token"):
            headers["X-Auth-Token"] = self.token
        if body is not None:
            headers["Content-Type"] = "application/json"
        request = urllib.request.Request(self.url + path,
            data=None if body is None else json.dumps(body).encode(), headers=headers)
        with urllib.request.urlopen(request, timeout=3) as response:
            data = response.read()
            return json.loads(data) if "application/json" in response.headers.get("Content-Type", "") else data

    @staticmethod
    def until(fn, timeout=15):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                result = fn()
                if result:
                    return result
            except (OSError, urllib.error.URLError):
                pass
            time.sleep(0.05)
        raise AssertionError("Timed out waiting for server state")

    def overview(self):
        return self.request("/api/admin/overview")

    def submit(self, priority="normal", delay=150):
        image = b"P6\n256 192\n255\n" + bytes((i * 17 + 23) % 256 for i in range(256 * 192 * 3))
        return self.request("/api/jobs", {"filename": "regression.ppm", "image_base64": base64.b64encode(image).decode(),
            "op": "gaussian_blur", "priority": priority, "tile_size": 64, "demo_delay_ms": delay})["job_id"]

    def job(self, jid):
        return self.request(f"/api/jobs/{jid}")

    def history(self, jid, tid):
        return self.request(f"/api/jobs/{jid}/tiles/{tid}/history")["attempts"]

    def complete(self, jid):
        return self.until(lambda: (j if j["status"] == "COMPLETED" else None) if (j := self.job(jid)) else None)

    def close(self):
        if self.proc is not None:
            # Includes workers if a failing regression leaves the scheduler blocked.
            try:
                os.killpg(self.proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            self.proc.wait(timeout=5)
            self.log.close()


def main():
    with tempfile.TemporaryDirectory(prefix="os_regression_") as directory:
        srv = Server(directory)
        try:
            srv.start()
            # Freeze the monitor so SIGCHLD and old socket HUP are ready together.
            idle = srv.overview()["workers"][0]["pid"]
            os.kill(srv.proc.pid, signal.SIGSTOP)
            os.kill(idle, signal.SIGKILL)
            time.sleep(0.1)
            os.kill(srv.proc.pid, signal.SIGCONT)
            srv.until(lambda: all(w["pid"] != idle for w in srv.overview()["workers"]), 5)
            print("[PASS] Simultaneous SIGCHLD/socket event does not block idle replacement", flush=True)

            jid = srv.submit(delay=350)
            try:
                srv.request(f"/api/jobs/{jid}/result.png")
                raise AssertionError("Incomplete job exposed a final image")
            except urllib.error.HTTPError as error:
                assert error.code == 404
            srv.until(lambda: srv.job(jid)["completed_tiles"] >= 4)
            before = srv.job(jid)
            committed = {t["tile_id"]: len(srv.history(jid, t["tile_id"])) for t in before["tiles"] if t["status"] == "COMPLETED"}
            _, png_before = None, srv.request(f"/api/jobs/{jid}/tiles/{next(iter(committed))}.png")
            workers = [w["pid"] for w in srv.overview()["workers"]]
            os.kill(srv.proc.pid, signal.SIGKILL)
            srv.proc.wait(timeout=5)
            srv.log.close()
            # Every worker, including the earlier replacement, must terminate.
            def no_live_workers():
                for pid in workers:
                    try:
                        state = Path(f"/proc/{pid}/stat").read_text().split(") ", 1)[1].split()[0]
                        if state != "Z":
                            return False
                    except FileNotFoundError:
                        pass
                return True
            srv.until(no_live_workers, 5)
            srv.start()
            done = srv.complete(jid)
            for tile in done["tiles"]:
                if tile["tile_id"] in committed:
                    assert len(srv.history(jid, tile["tile_id"])) == committed[tile["tile_id"]], "Committed tile was recomputed"
            assert png_before == srv.request(f"/api/jobs/{jid}/tiles/{next(iter(committed))}.png")
            print("[PASS] SIGKILL preserves committed tiles with a cache larger than working set; replacement workers exit", flush=True)

            # Same-priority tasks already queued must precede the newly requeued tile.
            jid2 = srv.submit(delay=500)
            busy = srv.until(lambda: next((w for w in srv.overview()["workers"] if w["busy"] and w["current_job_id"] == jid2), None))
            tid = busy["current_tile_id"]
            srv.request(f"/api/admin/workers/{busy['pid']}/kill", {})
            final = srv.complete(jid2)
            recovered = final["tiles"][tid]
            assert recovered["retry_count"] == 1
            retry_time = srv.history(jid2, tid)[-1]["dispatch_time_ms"]
            assert all(srv.history(jid2, t["tile_id"])[0]["dispatch_time_ms"] <= retry_time for t in final["tiles"] if t["tile_id"] >= 4), "Retry jumped ahead of FIFO queue"
            print("[PASS] Retry preserves priority and joins the tail of the same-priority queue", flush=True)

            backup = srv.request("/api/admin/fs/backup", {})["name"]
            active = srv.submit(delay=500)
            try:
                srv.request("/api/admin/fs/restore", {"name": backup})
                raise AssertionError("Restore accepted while jobs were active")
            except urllib.error.HTTPError as error:
                assert error.code == 409
            srv.complete(active)
            srv.request("/api/admin/fs/restore", {"name": backup})
            assert all(j["job_id"] != active for j in srv.request("/api/jobs")["jobs"])
            assert srv.request(f"/api/jobs/{jid}/result.png").startswith(b"\x89PNG")
            print("[PASS] Active restore rejected; idle restore retains completed job results", flush=True)
        finally:
            srv.close()


if __name__ == "__main__":
    main()
