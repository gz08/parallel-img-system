# ParallelImgOS

A Linux C++17 client-server system for parallel image processing, process fault recovery, and persistent storage in a custom inode-based filesystem.

Upload an image in a browser, choose an operation and priority, and follow its tiles as real worker processes execute them. Administrators can inspect queues, view execution histories, terminate workers to demonstrate recovery, and compare scheduling policies using actual image-processing workloads.

## Contents

- [Features](#features)
- [Requirements](#requirements)
- [Quick Start](#quick-start)
- [Access from Another Computer](#access-from-another-computer)
- [Using the Application](#using-the-application)
- [Terminal Client](#terminal-client)
- [Server Configuration](#server-configuration)
- [Testing](#testing)
- [Project Structure](#project-structure)
- [Implementation Notes](#implementation-notes)
- [Troubleshooting](#troubleshooting)
- [Third-Party Components and References](#third-party-components-and-references)

## Features

- **Browser access:** A responsive English/Chinese interface for image upload, progress tracking, cancellation, execution history, and result downloads. Browser users do not need to install a client.
- **Multiple clients and roles:** Concurrent HTTP and TCP access, ordinary-user job isolation, and an administrator dashboard.
- **Real multiprocessing:** A configurable Linux `fork()` worker pool, with four workers by default, communicating through Unix domain sockets.
- **Tile scheduling:** Non-preemptive priority FIFO, FCFS, shortest remaining job, and aging priority policies. Retries retain their job priority and enter the tail of that priority queue.
- **Eight image operations:** Grayscale, inversion, Gaussian blur, box blur, sharpening, Sobel edges, sepia, and brightness/contrast adjustment. Neighborhood filters use halo pixels across tile boundaries.
- **Custom storage:** A fixed-capacity disk image with a superblock, allocation bitmaps, 128-byte inodes, multi-level directories, and direct and indirect data pointers.
- **Fault recovery:** Worker termination detection, process replacement, tile retries, attempt histories, and duplicate-result rejection.
- **Crash resumption:** Committed tiles and job metadata are flushed to OSFS. Restarting the server preserves committed tiles and reschedules missing work.
- **Job cancellation:** Owners and administrators can cancel active jobs. Queued tiles are removed, affected workers are terminated and replaced, and cancelled jobs remain cancelled after a restart.
- **Storage experiments:** A configurable LRU block cache, capacity comparisons using the same access trace, and full-disk backup/restore.
- **Actual scheduling experiments:** Four policies process the same 42-tile ready batch using four real workers with demonstration delay disabled. Results include measured waiting and turnaround times, worker PIDs, and pixel verification against a serial reference.

## Requirements

| Component | Requirements |
| --- | --- |
| Windows quick start | Windows PowerShell and Docker Desktop using Linux containers |
| Docker on Linux/macOS | Docker Engine or Docker Desktop, with Docker Compose v2 |
| Native server build | Linux, a C++17 compiler, CMake 3.16+, Make, and POSIX threads |
| Browser client | A current web browser |
| Optional Windows client build | MinGW-w64 `g++` available on `PATH` |
| Python acceptance tests | Python 3; browser tests additionally require Playwright and Microsoft Edge |

The server runs on Linux, either natively or inside Docker. The Windows terminal client runs as a standalone executable.

## Quick Start

Run commands from the project root unless stated otherwise.

### Windows: Double-Click to Start

1. Install Docker Desktop and complete its initial setup with Linux containers enabled.
2. Double-click **[Start.cmd](Start.cmd)** in this folder.
3. The launcher checks Docker, starts Docker Desktop if necessary, builds and starts the server, and opens the browser at [http://127.0.0.1:8080](http://127.0.0.1:8080).
4. Sign in with one of the demonstration accounts below. Select **EN** in the top bar for the English interface.

The first build needs network access to download the base image and build dependencies. Subsequent launches reuse Docker's build cache. Closing the launcher window leaves the server running.

Double-click **[Stop.cmd](Stop.cmd)** to stop the server. Saved jobs, images, and backups remain in the Docker volume.

### Docker Compose

```bash
docker compose up -d --build
```

Open [http://127.0.0.1:8080](http://127.0.0.1:8080).

```bash
# Stop the service while preserving stored data.
docker compose stop

# Resume the existing service.
docker compose start

# Inspect server logs.
docker compose logs -f server
```

Compose publishes HTTP port `8080` and TCP port `9090`. It stores `/app/data` in a named `osfs-data` volume, including the OSFS image and backups.

### Native Linux

```bash
chmod +x build.sh
./build.sh

./build/imgserver --disk ./data/disk.img --disk-mb 64 --cache-blocks 256 \
  --workers 4 --http-port 8080 --tcp-port 9090 --demo-delay-ms 350 \
  --web-dir ./web
```

A missing disk image is formatted automatically. An existing image is mounted and its jobs are recovered. Press `Ctrl+C` to shut down normally.

### Demonstration Accounts

| Username | Password | Role |
| --- | --- | --- |
| `alice` | `alice123` | User |
| `bob` | `bob123` | User |
| `admin` | `admin123` | Administrator |

Ordinary users can submit, inspect, cancel, and download their own jobs. Administrators can inspect all jobs, cancel active jobs, manage workers, browse OSFS, create/restore backups, and run experiments.

## Access from Another Computer

The server computer performs the image processing. Other computers can use a browser without downloading software.

1. Connect both computers to a LAN that allows communication between devices.
2. Start the server with `Start.cmd` or Docker Compose.
3. Find the server computer's current LAN IPv4 address. The Windows launcher prints a **LAN dashboard** URL; `ipconfig` also shows the address.
4. On the other computer, open `http://SERVER_IP:8080`, replacing `SERVER_IP` with that address.
5. Sign in as `alice` or `bob`, upload an image, and submit a job. The server owner's administrator dashboard shows the same job and its worker activity.

If Windows Firewall blocks access, run the following once in an **administrator PowerShell** on the server computer:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\allow-lan.ps1
```

This allows inbound TCP ports `8080` and `9090` from the local subnet. If the classroom network isolates clients, connect both computers to a shared hotspot or another LAN that permits device-to-device connections. Recheck the server IP after changing networks.

## Using the Application

### Image Processing

1. Sign in and open the **Images** tab.
2. Choose an image or select **Use Sample Image**.
3. Select an operation and priority. Expand **Advanced Settings** to change tile size or demonstration delay.
4. Select **Submit Job** and follow the processed tiles on the result canvas.
5. Select a tile, or use the tile selector under **Execution History**, to inspect its attempts.
6. Download the image when the job completes, or select **Cancel Job** to stop an active job.

For native-client examples, a sample image is available at `docs/assets/sample_input.png`.

### Fault Recovery Demonstration

1. Sign in as `admin` and submit a job with a nonzero demonstration delay, such as `350` ms per tile.
2. Open **Scheduler** and stop a busy worker.
3. Observe the worker replacement, tile requeue, new execution attempt, and final result.

You can also terminate a worker from a Linux terminal. With Docker Compose, use the PID shown in the dashboard inside the server container's PID namespace:

```bash
docker compose exec server kill -9 WORKER_PID
```

### Storage and Scheduling Experiments

Open **Storage & Experiments** as an administrator:

- **LRU Cache:** Adjust capacity or compare hit rates for different capacities using a common block-access trace.
- **Disk Backups:** Create a full-disk backup. Restore is allowed only when all jobs and workers are idle.
- **Scheduling Experiment:** Run the actual four-policy comparison. Each policy uses a separate OSFS image and the same ready batch; the interactive server's worker pool remains available.

Scheduling experiment reports and disk images are written under `data/backups/experiment_*`. Waiting time is measured from the common batch release to tile dispatch; turnaround is measured from batch release to job completion. Short runs vary with system load. A batch that finishes before the 3000 ms aging threshold may produce similar results for aging priority and priority FIFO.

## Terminal Client

### Windows

Download `http://SERVER_IP:8080/downloads/teacher-client-windows.zip` from the running server and extract it. The package contains:

- `imgclient.exe`: Standalone terminal client.
- `start-client.cmd`: Prompts for the server IP and opens an interactive session.
- `run-demo.cmd`: Prompts for the server IP, submits a sample job, waits, and saves `result.png` locally.
- `sample_input.png`: Sample input image.

From PowerShell in the extracted folder:

```powershell
.\imgclient.exe --host SERVER_IP --user alice --pass alice123 --submit sample_input.png --op gaussian_blur --priority normal --tile-size 64 --delay-ms 350 --wait --out result.png
```

To rebuild the Windows package on the development computer:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-windows-client.ps1
```

This requires MinGW-w64. It produces `dist/windows/imgclient.exe` and `web/downloads/teacher-client-windows.zip`. After rebuilding the package, rerun `Start.cmd` or `docker compose up -d --build` to serve the updated download.

### Linux

```bash
./build/imgclient --host SERVER_IP --port 9090 --user alice --pass alice123 \
  --submit ./docs/assets/sample_input.png --op gaussian_blur --priority normal \
  --tile-size 64 --delay-ms 350 --wait --out result.png
```

### Interactive Commands

Start an interactive session by omitting `--submit`:

```bash
./build/imgclient --host SERVER_IP --user alice --pass alice123
```

| Command | Purpose |
| --- | --- |
| `submit <path> <operation> <priority> <tile_size> <delay_ms>` | Upload a local image and submit a job |
| `jobs` | List accessible jobs |
| `status <job_id>` | Inspect job and tile states |
| `history <job_id> <tile_id>` | Inspect execution attempts and related events |
| `cancel <job_id>` | Cancel an active job |
| `download <job_id> <output.png>` | Save a completed result locally |
| `overview` | Inspect queues, workers, and events as an administrator |
| `kill <pid>` | Terminate a worker as an administrator |
| `fs_ls <path>` | List an OSFS directory as an administrator |
| `fs_stat` | Show filesystem usage and cache statistics |
| `quit` | Close the connection |

Quote file paths containing spaces. Use `imgclient.exe` instead of `./build/imgclient` on Windows.

## Server Configuration

| Option | Default | Purpose |
| --- | --- | --- |
| `--disk` | `./data/disk.img` | OSFS backing image |
| `--disk-mb` | `64` | Capacity when creating a disk image, in MB |
| `--cache-blocks` | `256` | LRU cache capacity in 4 KB blocks |
| `--workers` | `4` | Worker process count; use at least four for the classroom demonstration |
| `--http-port` | `8080` | Browser and REST API port |
| `--tcp-port` | `9090` | Terminal client port |
| `--demo-delay-ms` | `350` | Default per-tile demonstration delay |
| `--web-dir` | `./web` | Web interface directory |
| `--backup-dir` | `./data/backups` | Backup and experiment output directory |
| `--format` | Disabled | Recreate the disk image, replacing its stored contents |

Set demonstration delay to `0` when measuring performance. The scheduling experiment already does this automatically. Job submissions can specify their own delay; changing the global default does not alter already-submitted jobs.

## Testing

### Linux Unit and Integration Tests

After building, run:

```bash
./build/test_osfs
./build/test_filters
./build/test_scheduler_storage
python3 scripts/regression_verify.py
python3 scripts/e2e_verify.py
python3 scripts/test_extensions.py
```

With the Compose server running, the same checks can run inside its Linux container:

```bash
docker compose exec server ./build/test_osfs
docker compose exec server ./build/test_filters
docker compose exec server ./build/test_scheduler_storage
docker compose exec server python3 scripts/regression_verify.py
docker compose exec server python3 scripts/e2e_verify.py
docker compose exec server python3 scripts/test_extensions.py
```

| Check | Coverage |
| --- | --- |
| `test_osfs` | Directories, remount persistence, indirect blocks, ENOSPC rollback, backup/restore, and LRU comparisons |
| `test_filters` | Exact serial-versus-tiled equality for all eight operations, including irregular image edges |
| `test_scheduler_storage` | Rejection and cleanup when job metadata cannot be saved |
| `regression_verify.py` | Worker replacement, FIFO retries, committed-tile persistence after server termination, and restore restrictions |
| `e2e_verify.py` | User roles, priority dispatch, both worker-kill paths, concurrent TCP clients, pixel comparisons, crash resumption, and extensions |
| `test_extensions.py` | Cancellation permissions and persistence, real four-policy execution, pixel verification, and main-service availability |

Additional tools:

```bash
# Compare worker counts with demonstration delay disabled.
python3 scripts/bench_speedup.py

# Verify a downloaded result against a full-image serial reference.
./build/image_reference input.png gaussian_blur result.png

# Run the real scheduling experiment directly.
./build/imgbenchmark ./data/manual-experiment
```

### Windows and Browser Acceptance

These checks use a running server and create demonstration jobs. Run them on Windows with Python, Docker, and the built project image available. Browser acceptance additionally requires the Python `playwright` package and Microsoft Edge.

```powershell
python scripts/verify_windows_client.py --host 127.0.0.1
python scripts/verify_ui.py --url http://127.0.0.1:8080
```

Browser checks cover submission, cancellation, download, keyboard-accessible history and tabs, actual scheduling experiments, English/Chinese layouts from 320 to 1440 pixels, reduced motion, and JavaScript errors. Screenshots are saved to `output/ui-review/`.

## Project Structure

```text
parallel-img-system/
|-- Start.cmd                 # Double-click Windows startup
|-- Stop.cmd                  # Double-click Windows shutdown
|-- README.md
|-- compose.yaml              # Service, ports, and persistent volume
|-- Dockerfile
|-- CMakeLists.txt
|-- build.sh                  # Native Linux build
|-- include/                  # C++ headers
|-- src/
|   |-- benchmark/            # Actual scheduling experiment executable
|   |-- client/               # Windows/Linux TCP client
|   |-- common/               # JSON, CRC32, Base64, and time helpers
|   |-- img/                  # Codecs and filters
|   |-- ipc/                  # Framed IPC and worker loop
|   |-- osfs/                 # Inode filesystem and block cache
|   `-- server/               # Authentication, scheduling, HTTP, and TCP
|-- web/                      # Browser interface and optional client download
|-- tests/                    # C++ verification tools
|-- scripts/                  # Launchers, packaging, and acceptance checks
|-- third_party/              # Image codec libraries
|-- docs/                     # Screenshots, sample images, and earlier test materials
|-- dist/windows/             # Packaged Windows terminal client
`-- output/                   # Generated screenshots and other artifacts
```

## Implementation Notes

- The server's scheduler uses a mutex to coordinate submissions, queues, worker state, result commits, and cancellation. OSFS protects filesystem operations with a recursive mutex.
- Each worker handles one tile at a time. Neighborhood operations receive an expanded input region while returning only the tile's own pixels.
- `SIGCHLD`, a self-pipe, `poll()`, and IPC EOF detection drive worker recovery. Ready events are checked against the current worker PID and descriptor before use.
- A failed tile is retried at its original priority. Only the active attempt can commit a tile, so retries do not increment completion twice.
- Original images, metadata, committed tiles, and final images are saved under `/jobs/<id>/` inside OSFS. The final download becomes available only after the job completes.
- Atomic file replacement stages new data separately and rolls back failed allocations. Job acceptance checks metadata persistence before reporting success.
- Cancellation retains the original image and committed tiles for inspection. It stops unfinished work rather than deleting the job.
- The worker pool runs on one Linux host. Final PNG encoding is serial, and filesystem locking is coarse, so additional workers do not guarantee proportional speedups.

## Troubleshooting

| Symptom | Action |
| --- | --- |
| `Start.cmd` reports Docker is missing | Install Docker Desktop, complete setup, and enable Linux containers |
| Docker does not become ready | Open Docker Desktop, resolve its reported startup issue, and rerun `Start.cmd` |
| Port `8080` or `9090` is already in use | Stop the conflicting service or change the Compose host-port mappings |
| The server computer works, but another computer cannot connect | Check the current LAN IP, local-subnet firewall rule, and network client isolation |
| The browser shows an older interface | Refresh with `Ctrl+F5` after rebuilding the server |
| A backup cannot be restored | Wait for all active jobs and workers to become idle, then retry |
| A submission fails with insufficient space or inodes | Inspect filesystem usage; increase disk capacity when creating a new image if the current capacity is insufficient |
| The optional Windows client download is missing | Build the Windows package and rebuild the Docker service; browser access remains available |

## Third-Party Components and References

- [stb_image and stb_image_write](https://github.com/nothings/stb): Image decoding and PNG encoding. The bundled headers contain their license terms.
- [Vercel Web Design Guidelines](https://skills.sh/vercel-labs/agent-skills/web-design-guidelines): Reference for interface accessibility, interaction, and content cleanup.

The process pool, tile scheduler, recovery logic, filesystem, block cache, HTTP/TCP services, and application interface are implemented in this project. Image codec functions use the bundled stb libraries.
