"""Exercise the downloadable Windows EXE against a running Linux server."""
import argparse
import io
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import urllib.request
import urllib.error
import zipfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="127.0.0.1")
    args = parser.parse_args()
    base = f"http://{args.host}:8080"

    def request(path, body=None, token=None):
        headers = {"Content-Type": "application/json"}
        if token:
            headers["X-Auth-Token"] = token
        req = urllib.request.Request(base + path, data=None if body is None else json.dumps(body).encode(), headers=headers)
        with urllib.request.urlopen(req, timeout=10) as response:
            data = response.read()
            return json.loads(data) if "application/json" in response.headers.get("Content-Type", "") else data

    with tempfile.TemporaryDirectory(prefix="windows_client_") as directory:
        root = Path(directory)
        package = request("/downloads/teacher-client-windows.zip")
        with zipfile.ZipFile(io.BytesIO(package)) as archive:
            archive.extractall(root)
        exe = str(root / "imgclient.exe")
        env = dict(os.environ)
        env["PATH"] = str(Path(os.environ["SystemRoot"]) / "System32")
        subprocess.run([exe, "--help"], env=env, stdout=subprocess.DEVNULL, check=True)
        print("[PASS] Downloaded Windows EXE runs without MinGW or compiler DLLs", flush=True)

        (root / "sample input.png").write_bytes((root / "sample_input.png").read_bytes())
        processes = []
        for user, op, priority in [("alice", "gaussian_blur", "normal"), ("bob", "sobel_edge", "high")]:
            command = [exe, "--host", args.host, "--user", user, "--pass", user + "123",
                "--submit", "sample input.png", "--op", op, "--priority", priority,
                "--tile-size", "64", "--delay-ms", "200", "--wait", "--out", f"{user} output.png"]
            processes.append((user, op, subprocess.Popen(command, cwd=root, env=env,
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)))
        admin = request("/api/login", {"username": "admin", "password": "admin123"})["token"]
        ids = []
        try:
            for user, op, process in processes:
                output, _ = process.communicate(timeout=30)
                assert process.returncode == 0, output
                jid = int(re.search(r"job_id=(\d+)", output).group(1))
                ids.append(jid)
                job = request(f"/api/jobs/{jid}", token=admin)
                assert job["owner"] == user and job["status"] == "COMPLETED"
                assert job["filename"] == "sample input.png"
                pixels = (root / f"{user} output.png").read_bytes()
                assert pixels == request(f"/api/jobs/{jid}/result.png", token=admin)
                subprocess.run(["docker", "run", "--rm", "--mount", f"type=bind,source={root},target=/verify,readonly",
                    "parallel-img-os:latest", "./build/image_reference", "/verify/sample input.png", op,
                    f"/verify/{user} output.png"], check=True)
                print(f"[PASS] Windows {user} -> Linux Job #{jid}: server-visible state and downloaded pixels agree", flush=True)
            commands = f"jobs\nstatus {ids[0]}\nhistory {ids[0]} 0\ndownload {ids[0]} \"interactive result.png\"\nquit\n"
            terminal = subprocess.run([exe, "--host", args.host, "--user", "alice", "--pass", "alice123"],
                input=commands, cwd=root, env=env, capture_output=True, text=True, timeout=10)
            assert terminal.returncode == 0 and "SUCCEEDED" in terminal.stdout
            assert (root / "interactive result.png").read_bytes() == (root / "alice output.png").read_bytes()
            alice = request("/api/login", {"username": "alice", "password": "alice123"})["token"]
            try:
                request(f"/api/jobs/{ids[1]}", token=alice)
                raise AssertionError("Alice accessed Bob's job")
            except urllib.error.HTTPError as error:
                assert error.code == 403
            print("[PASS] Terminal jobs/status/history/download and per-user isolation", flush=True)
        finally:
            for _, _, process in processes:
                if process.poll() is None:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    main()
