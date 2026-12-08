#!/usr/bin/env python3
"""Acceptance checks for cancellation and actual scheduling experiments."""
import json
import tempfile
import time
import urllib.error
import urllib.request
from regression_verify import Server


def main():
    with tempfile.TemporaryDirectory(prefix="extensions_") as directory:
        server = Server(directory)
        try:
            server.start()
            alice = server.request("/api/login", {"username": "alice", "password": "alice123"})["token"]
            bob = server.request("/api/login", {"username": "bob", "password": "bob123"})["token"]

            def cancel(jid, token):
                request = urllib.request.Request(server.url + f"/api/jobs/{jid}/cancel", data=b"{}",
                    headers={"Content-Type": "application/json", "X-Auth-Token": token})
                with urllib.request.urlopen(request, timeout=5) as response:
                    return json.loads(response.read())

            # Submit with Alice's ownership while retaining the admin session for inspection.
            admin = server.token
            server.token = alice
            jid = server.submit(delay=400)
            server.token = admin
            try:
                cancel(jid, bob)
                raise AssertionError("Non-owner cancelled a job")
            except urllib.error.HTTPError as error:
                assert error.code == 403
            server.until(lambda: server.job(jid)["completed_tiles"] >= 4)
            result = cancel(jid, alice)
            assert result["status"] == "CANCELLED"
            before = server.job(jid)["completed_tiles"]
            server.until(lambda: all(not w["busy"] for w in server.overview()["workers"]))
            assert len(server.overview()["workers"]) == 4
            time.sleep(0.1)
            job = server.job(jid)
            assert job["status"] == "CANCELLED" and job["completed_tiles"] == before
            assert any(t["status"] == "CANCELLED" for t in job["tiles"])
            overview = server.overview()
            assert all(q["job_id"] != jid for q in overview["high_queue"] + overview["normal_queue"])
            try:
                server.request(f"/api/jobs/{jid}/result.png")
                raise AssertionError("Cancelled job exposed a final image")
            except urllib.error.HTTPError as error:
                assert error.code == 404
            server.close()
            server.start()
            assert server.job(jid)["status"] == "CANCELLED", "Restart resumed a cancelled job"
            print("[PASS] Owner-only cancellation, worker replacement, queue removal and persistent cancelled state", flush=True)

            main_job = server.submit(delay=150)
            before_jobs = {j["job_id"] for j in server.request("/api/jobs")["jobs"]}
            report = server.request("/api/admin/scheduler/benchmark", {})
            assert report["mode"] == "real" and report["workers"] == 4 and report["demo_delay_ms"] == 0
            assert {r["policy"] for r in report["results"]} == {"priority_fifo", "fcfs", "sjf", "aging_priority"}
            for row in report["results"]:
                assert row["total_tiles"] == row["completed_tiles"] == 42
                assert row["pixels_verified"] is True
                assert len(row["worker_pids"]) == 4 and row["makespan_ms"] > 0
                assert len(row["jobs"]) == 4
                assert all(j["status"] == "COMPLETED" for j in row["jobs"])
            assert before_jobs == {j["job_id"] for j in server.request("/api/jobs")["jobs"]}
            server.complete(main_job)
            finished = server.submit(delay=0)
            server.complete(finished)
            try:
                cancel(finished, server.token)
                raise AssertionError("Completed job was cancelled")
            except urllib.error.HTTPError as error:
                assert error.code == 409
            print("[PASS] Four actual policies run identical 42-tile workload with real PIDs and verified pixels; main service stays usable", flush=True)
        finally:
            server.close()


if __name__ == "__main__":
    main()
