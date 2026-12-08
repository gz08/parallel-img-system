#include "server/scheduler.hpp"
#include "ipc/protocol.hpp"
#include "ipc/worker.hpp"
#include "common/crc32.hpp"
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace server {

static int g_sigchld_write_fd = -1;

static void sigchld_handler(int) {
    if (g_sigchld_write_fd >= 0) {
        int saved = errno;
        uint8_t b = 1;
        ssize_t r = ::write(g_sigchld_write_fd, &b, 1);
        (void)r;
        errno = saved;
    }
}

static void set_nonblocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void drain_pipe(int fd) {
    uint8_t buf[256];
    while (::read(fd, buf, sizeof(buf)) > 0) {}
}

std::string priority_to_string(Priority p) {
    return p == Priority::HIGH ? "high" : "normal";
}

bool parse_priority(const std::string& s, Priority& out) {
    if (s == "high" || s == "HIGH" || s == "1") { out = Priority::HIGH; return true; }
    if (s == "normal" || s == "NORMAL" || s == "0" || s.empty()) { out = Priority::NORMAL; return true; }
    return false;
}

std::string policy_to_string(SchedPolicy p) {
    switch (p) {
        case SchedPolicy::PRIORITY_FIFO: return "priority_fifo";
        case SchedPolicy::FCFS: return "fcfs";
        case SchedPolicy::SJF: return "sjf";
        case SchedPolicy::AGING_PRIORITY: return "aging_priority";
    }
    return "priority_fifo";
}

bool parse_policy(const std::string& s, SchedPolicy& out) {
    if (s == "priority_fifo" || s == "PRIORITY_FIFO") { out = SchedPolicy::PRIORITY_FIFO; return true; }
    if (s == "fcfs" || s == "FCFS") { out = SchedPolicy::FCFS; return true; }
    if (s == "sjf" || s == "SJF") { out = SchedPolicy::SJF; return true; }
    if (s == "aging_priority" || s == "AGING_PRIORITY" || s == "aging") { out = SchedPolicy::AGING_PRIORITY; return true; }
    return false;
}

std::string tile_status_to_string(TileStatus s) {
    switch (s) {
        case TileStatus::PENDING: return "PENDING";
        case TileStatus::RUNNING: return "RUNNING";
        case TileStatus::COMPLETED: return "COMPLETED";
        case TileStatus::CANCELLED: return "CANCELLED";
    }
    return "PENDING";
}

std::string job_status_to_string(JobStatus s) {
    switch (s) {
        case JobStatus::PENDING: return "PENDING";
        case JobStatus::RUNNING: return "RUNNING";
        case JobStatus::COMPLETED: return "COMPLETED";
        case JobStatus::FAILED: return "FAILED";
        case JobStatus::CANCELLED: return "CANCELLED";
    }
    return "PENDING";
}

Scheduler::Scheduler(osfs::OSFileSystem& fs, int num_workers, int64_t default_demo_delay_ms)
    : fs_(fs),
      num_workers_(std::max(1, num_workers)),
      default_demo_delay_ms_(default_demo_delay_ms) {}

Scheduler::~Scheduler() {
    stop();
}

bool Scheduler::start() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (running_) return true;

    fs_.mkdir_p("/system");
    fs_.mkdir_p("/jobs");

    if (::pipe2(sigchld_pipe_, O_CLOEXEC) != 0 || ::pipe2(wakeup_pipe_, O_CLOEXEC) != 0) {
        return false;
    }
    set_nonblocking(sigchld_pipe_[0]);
    set_nonblocking(sigchld_pipe_[1]);
    set_nonblocking(wakeup_pipe_[0]);
    set_nonblocking(wakeup_pipe_[1]);

    g_sigchld_write_fd = sigchld_pipe_[1];
    struct sigaction sa{};
    sa.sa_handler = sigchld_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    ::sigaction(SIGCHLD, &sa, nullptr);
    ::signal(SIGPIPE, SIG_IGN);

    recover_jobs_from_fs_locked();

    workers_.clear();
    workers_.resize(static_cast<size_t>(num_workers_));
    for (int i = 0; i < num_workers_; ++i) {
        workers_[i].slot_id = i;
        if (!spawn_worker_in_slot(i)) {
            return false;
        }
    }

    running_ = true;
    dispatch_ready_tiles_locked();
    monitor_thread_ = std::thread(&Scheduler::monitor_loop, this);
    return true;
}

void Scheduler::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    wakeup_loop();
    if (monitor_thread_.joinable()) {
        monitor_thread_.join();
    }

    std::lock_guard<std::mutex> lk(mtx_);
    g_sigchld_write_fd = -1;
    for (auto& w : workers_) {
        if (w.ipc_fd >= 0) {
            ipc::send_msg(w.ipc_fd, ipc::MsgType::SHUTDOWN, nullptr, 0);
            ::close(w.ipc_fd);
            w.ipc_fd = -1;
        }
        if (w.pid > 0) {
            int st = 0;
            ::waitpid(w.pid, &st, 0);
            w.pid = -1;
        }
    }
    if (sigchld_pipe_[0] >= 0) ::close(sigchld_pipe_[0]);
    if (sigchld_pipe_[1] >= 0) ::close(sigchld_pipe_[1]);
    if (wakeup_pipe_[0] >= 0) ::close(wakeup_pipe_[0]);
    if (wakeup_pipe_[1] >= 0) ::close(wakeup_pipe_[1]);
    sigchld_pipe_[0] = sigchld_pipe_[1] = wakeup_pipe_[0] = wakeup_pipe_[1] = -1;
    fs_.flush();
}

void Scheduler::wakeup_loop() {
    if (wakeup_pipe_[1] >= 0) {
        uint8_t b = 1;
        ssize_t r = ::write(wakeup_pipe_[1], &b, 1);
        (void)r;
    }
}

bool Scheduler::spawn_worker_in_slot(int slot_id) {
    int sv[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
        return false;
    }
    int buf_sz = 4 * 1024 * 1024;
    ::setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &buf_sz, sizeof(buf_sz));
    ::setsockopt(sv[0], SOL_SOCKET, SO_RCVBUF, &buf_sz, sizeof(buf_sz));
    ::setsockopt(sv[1], SOL_SOCKET, SO_SNDBUF, &buf_sz, sizeof(buf_sz));
    ::setsockopt(sv[1], SOL_SOCKET, SO_RCVBUF, &buf_sz, sizeof(buf_sz));

    pid_t pid = ::fork();
    if (pid < 0) {
        ::close(sv[0]);
        ::close(sv[1]);
        return false;
    }
    if (pid == 0) {
        // Child worker process
        ::close(sv[0]);
        for (const auto& other : workers_) {
            if (other.ipc_fd >= 0) ::close(other.ipc_fd);
        }
        if (sigchld_pipe_[0] >= 0) ::close(sigchld_pipe_[0]);
        if (sigchld_pipe_[1] >= 0) ::close(sigchld_pipe_[1]);
        if (wakeup_pipe_[0] >= 0) ::close(wakeup_pipe_[0]);
        if (wakeup_pipe_[1] >= 0) ::close(wakeup_pipe_[1]);
        ::signal(SIGCHLD, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        int code = ipc::run_worker_process(sv[1]);
        ::_exit(code);
    }

    // Parent server process
    ::close(sv[1]);
    WorkerSlot& w = workers_[static_cast<size_t>(slot_id)];
    w.slot_id = slot_id;
    w.pid = pid;
    w.ipc_fd = sv[0];
    w.busy = false;
    w.current_job_id = 0;
    w.current_tile_id = 0;
    w.current_attempt_id = 0;
    w.dispatch_time_ms = 0;

    add_event_locked("WORKER_SPAWNED", 0, 0, 0, pid, "",
                     "Spawned worker slot #" + std::to_string(slot_id) + " (PID=" + std::to_string(pid) + ")");
    return true;
}

void Scheduler::add_event_locked(const std::string& type, uint64_t job_id, uint32_t tile_id, uint32_t attempt_id, int32_t pid, const std::string& prio, const std::string& detail) {
    SchedEvent ev;
    ev.seq = next_event_seq_++;
    ev.timestamp_ms = common::now_ms();
    ev.type = type;
    ev.job_id = job_id;
    ev.tile_id = tile_id;
    ev.attempt_id = attempt_id;
    ev.worker_pid = pid;
    ev.priority = prio;
    ev.detail = detail;
    events_.push_back(std::move(ev));
    if (events_.size() > 1000) events_.pop_front();
}

bool Scheduler::persist_next_job_id_locked(std::string* err) {
    return fs_.write_file_atomic("/system/next_job_id", std::to_string(next_job_id_), err);
}

bool Scheduler::persist_job_meta_locked(const JobInfo& job, std::string* err) {
    common::JsonValue root = common::JsonValue::object();
    root["job_id"] = job.job_id;
    root["owner"] = job.owner;
    root["filename"] = job.filename;
    root["op"] = img::op_to_string(job.op);
    root["priority"] = priority_to_string(job.priority);
    root["width"] = job.width;
    root["height"] = job.height;
    root["tile_size"] = job.tile_size;
    root["demo_delay_ms"] = job.demo_delay_ms;
    root["status"] = job_status_to_string(job.status);
    root["created_ms"] = job.created_ms;
    root["started_ms"] = job.started_ms;
    root["completed_ms"] = job.completed_ms;
    root["total_tiles"] = job.total_tiles;
    root["completed_tiles"] = job.completed_tiles;

    common::JsonValue tarr = common::JsonValue::array();
    for (const auto& t : job.tiles) {
        common::JsonValue tj = common::JsonValue::object();
        tj["tile_id"] = t.tile_id;
        tj["x"] = t.x;
        tj["y"] = t.y;
        tj["w"] = t.w;
        tj["h"] = t.h;
        tj["status"] = tile_status_to_string(t.status);
        tj["retry_count"] = t.retry_count;
        common::JsonValue aarr = common::JsonValue::array();
        for (const auto& a : t.attempts) {
            common::JsonValue aj = common::JsonValue::object();
            aj["attempt_id"] = a.attempt_id;
            aj["worker_pid"] = a.worker_pid;
            aj["worker_slot"] = a.worker_slot;
            aj["dispatch_time_ms"] = a.dispatch_time_ms;
            aj["end_time_ms"] = a.end_time_ms;
            aj["status"] = a.status;
            aj["note"] = a.note;
            aarr.push_back(std::move(aj));
        }
        tj["attempts"] = std::move(aarr);
        tarr.push_back(std::move(tj));
    }
    root["tiles"] = std::move(tarr);

    std::string dir = "/jobs/" + std::to_string(job.job_id);
    std::string reason;
    bool ok = fs_.mkdir_p(dir, &reason) && fs_.write_file_atomic(dir + "/meta.json", root.dump(), &reason) && fs_.flush();
    if (!ok) {
        if (reason.empty()) reason = "Failed flushing OSFS job data";
        if (err) *err = reason;
        add_event_locked("FS_WRITE_ERROR", job.job_id, 0, 0, 0, priority_to_string(job.priority), reason);
    }
    return ok;
}

bool Scheduler::ensure_job_input_loaded_locked(JobInfo& job) {
    if (job.input_loaded && job.input_img.valid()) return true;
    std::vector<uint8_t> raw;
    std::string path = "/jobs/" + std::to_string(job.job_id) + "/input.bin";
    if (!fs_.read_file(path, raw)) return false;
    if (!img::decode_image(raw.data(), raw.size(), job.input_img)) return false;
    job.input_loaded = true;
    return true;
}

void Scheduler::finalize_job_if_complete_locked(JobInfo& job) {
    if (job.completed_tiles < job.total_tiles) return;
    if (job.status == JobStatus::COMPLETED) return;
    if (job.status == JobStatus::FAILED || job.status == JobStatus::CANCELLED) return;

    // Stitch all tiles from OSFS tile files to verify complete persistence
    img::Image stitched;
    stitched.width = job.width;
    stitched.height = job.height;
    stitched.channels = 3;
    stitched.pixels.assign(static_cast<size_t>(job.width) * job.height * 3, 0);

    std::string job_dir = "/jobs/" + std::to_string(job.job_id);
    for (const auto& t : job.tiles) {
        std::vector<uint8_t> tile_raw;
        std::string tpath = job_dir + "/tiles/tile_" + std::to_string(t.tile_id) + ".raw";
        size_t expected = static_cast<size_t>(t.w) * t.h * 3;
        if (!fs_.read_file(tpath, tile_raw) || tile_raw.size() != expected) {
            return; // Not ready
        }
        for (int row = 0; row < t.h; ++row) {
            const uint8_t* src = tile_raw.data() + static_cast<size_t>(row) * t.w * 3;
            uint8_t* dst = stitched.pixels.data() + (static_cast<size_t>(t.y + row) * job.width + t.x) * 3;
            std::memcpy(dst, src, static_cast<size_t>(t.w) * 3);
        }
    }

    std::vector<uint8_t> out_png;
    if (!img::encode_png(stitched, out_png) || !fs_.write_file_atomic(job_dir + "/result.png", out_png)) {
        job.status = JobStatus::FAILED;
        persist_job_meta_locked(job);
        return;
    }

    job.result_img = std::move(stitched);
    job.result_loaded = true;
    job.status = JobStatus::COMPLETED;
    job.completed_ms = common::now_ms();
    if (!persist_job_meta_locked(job)) {
        job.status = JobStatus::FAILED;
        job.completed_ms = 0;
        return;
    }

    add_event_locked("JOB_COMPLETED", job.job_id, 0, 0, 0, priority_to_string(job.priority),
                     "Job #" + std::to_string(job.job_id) + " stitched and saved (" +
                     std::to_string(job.total_tiles) + " tiles, " +
                     std::to_string(job.completed_ms - job.created_ms) + " ms)");
}

void Scheduler::recover_jobs_from_fs_locked() {
    jobs_.clear();
    high_queue_.clear();
    normal_queue_.clear();

    std::string next_str;
    if (fs_.read_file_text("/system/next_job_id", next_str)) {
        try {
            next_job_id_ = std::max<uint64_t>(1, std::stoull(next_str));
        } catch (...) {
            next_job_id_ = 1;
        }
    }

    std::vector<osfs::DirEntryInfo> entries;
    if (!fs_.list_dir("/jobs", entries)) return;

    std::vector<uint64_t> job_ids;
    for (const auto& e : entries) {
        if (e.type == osfs::INODE_DIR && e.name != "." && e.name != "..") {
            try {
                job_ids.push_back(std::stoull(e.name));
            } catch (...) {}
        }
    }
    std::sort(job_ids.begin(), job_ids.end());

    for (uint64_t jid : job_ids) {
        std::string meta_path = "/jobs/" + std::to_string(jid) + "/meta.json";
        std::string meta_txt;
        if (!fs_.read_file_text(meta_path, meta_txt)) continue;
        try {
            auto root = common::JsonValue::parse(meta_txt);
            JobInfo job;
            job.job_id = static_cast<uint64_t>(root.get("job_id").as_int(static_cast<int64_t>(jid)));
            job.owner = root.get("owner").as_string();
            job.filename = root.get("filename").as_string();
            img::parse_op(root.get("op").as_string(), job.op);
            parse_priority(root.get("priority").as_string(), job.priority);
            job.width = static_cast<int>(root.get("width").as_int());
            job.height = static_cast<int>(root.get("height").as_int());
            job.tile_size = static_cast<int>(root.get("tile_size").as_int(64));
            job.demo_delay_ms = root.get("demo_delay_ms").as_int(0);
            job.created_ms = root.get("created_ms").as_int();
            job.started_ms = root.get("started_ms").as_int();
            job.completed_ms = root.get("completed_ms").as_int();
            job.total_tiles = static_cast<uint32_t>(root.get("total_tiles").as_int());

            std::string st_str = root.get("status").as_string();
            if (st_str == "COMPLETED") job.status = JobStatus::COMPLETED;
            else if (st_str == "FAILED") job.status = JobStatus::FAILED;
            else if (st_str == "CANCELLED") job.status = JobStatus::CANCELLED;
            else job.status = JobStatus::RUNNING;

            std::string job_dir = "/jobs/" + std::to_string(job.job_id);
            job.result_img.width = job.width;
            job.result_img.height = job.height;
            job.result_img.channels = 3;
            job.result_img.pixels.assign(static_cast<size_t>(job.width) * job.height * 3, 0);
            job.result_loaded = true;

            uint32_t committed_count = 0;
            std::vector<uint32_t> missing_tiles;

            for (const auto& tj : root.get("tiles").as_array()) {
                TileInfo t;
                t.tile_id = static_cast<uint32_t>(tj.get("tile_id").as_int());
                t.x = static_cast<int>(tj.get("x").as_int());
                t.y = static_cast<int>(tj.get("y").as_int());
                t.w = static_cast<int>(tj.get("w").as_int());
                t.h = static_cast<int>(tj.get("h").as_int());
                t.retry_count = static_cast<uint32_t>(tj.get("retry_count").as_int());

                for (const auto& aj : tj.get("attempts").as_array()) {
                    TileAttempt a;
                    a.attempt_id = static_cast<uint32_t>(aj.get("attempt_id").as_int());
                    a.worker_pid = static_cast<int32_t>(aj.get("worker_pid").as_int());
                    a.worker_slot = static_cast<int>(aj.get("worker_slot").as_int());
                    a.dispatch_time_ms = aj.get("dispatch_time_ms").as_int();
                    a.end_time_ms = aj.get("end_time_ms").as_int();
                    a.status = aj.get("status").as_string();
                    a.note = aj.get("note").as_string();
                    if (a.status == "RUNNING") {
                        a.status = "FAILED_SERVER_CRASH";
                        a.end_time_ms = common::now_ms();
                        a.note = "Interrupted by server exit before commit";
                    }
                    next_attempt_id_ = std::max(next_attempt_id_, a.attempt_id + 1);
                    t.attempts.push_back(std::move(a));
                }

                // Verify actual committed tile file on OSFS
                std::vector<uint8_t> tile_raw;
                std::string tpath = job_dir + "/tiles/tile_" + std::to_string(t.tile_id) + ".raw";
                size_t expected = static_cast<size_t>(t.w) * t.h * 3;
                if (fs_.read_file(tpath, tile_raw) && tile_raw.size() == expected) {
                    t.status = TileStatus::COMPLETED;
                    ++committed_count;
                    for (int row = 0; row < t.h; ++row) {
                        const uint8_t* src = tile_raw.data() + static_cast<size_t>(row) * t.w * 3;
                        uint8_t* dst = job.result_img.pixels.data() + (static_cast<size_t>(t.y + row) * job.width + t.x) * 3;
                        std::memcpy(dst, src, static_cast<size_t>(t.w) * 3);
                    }
                } else {
                    if (tj.get("status").as_string() == "RUNNING") {
                        ++t.retry_count;
                    }
                    t.status = job.status == JobStatus::CANCELLED ? TileStatus::CANCELLED : TileStatus::PENDING;
                    if (job.status != JobStatus::CANCELLED) missing_tiles.push_back(t.tile_id);
                }
                job.tiles.push_back(std::move(t));
            }

            job.completed_tiles = committed_count;
            next_job_id_ = std::max(next_job_id_, job.job_id + 1);

            if (job.status != JobStatus::FAILED && job.status != JobStatus::CANCELLED) {
                if (missing_tiles.empty() && committed_count == job.total_tiles) {
                    if (!fs_.exists(job_dir + "/result.png")) {
                        finalize_job_if_complete_locked(job);
                    } else {
                        job.status = JobStatus::COMPLETED;
                    }
                } else {
                    // Server crash recovery: re-enqueue only missing tiles!
                    job.status = JobStatus::RUNNING;
                    int64_t now = common::now_ms();
                    for (uint32_t tid : missing_tiles) {
                        ReadyItem item{job.job_id, tid, job.priority, now};
                        if (job.priority == Priority::HIGH) high_queue_.push_back(item);
                        else normal_queue_.push_back(item);
                    }
                    persist_job_meta_locked(job);
                    add_event_locked("SERVER_RESUMED", job.job_id, 0, 0, 0, priority_to_string(job.priority),
                                     "Resumed incomplete Job #" + std::to_string(job.job_id) + ": preserved " +
                                     std::to_string(committed_count) + "/" + std::to_string(job.total_tiles) +
                                     " tiles, re-queued " + std::to_string(missing_tiles.size()) + " missing tiles");
                }
            }

            jobs_[job.job_id] = std::move(job);
        } catch (...) {
            continue;
        }
    }
}

bool Scheduler::restore_backup(const std::string& path, std::string* err, bool* busy) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (busy) *busy = false;
    bool active = std::any_of(workers_.begin(), workers_.end(), [](const WorkerSlot& w) { return w.busy; });
    for (const auto& entry : jobs_) {
        active = active || entry.second.status == JobStatus::PENDING || entry.second.status == JobStatus::RUNNING;
    }
    if (active) {
        if (busy) *busy = true;
        if (err) *err = "Wait for all active jobs to finish before restoring a backup";
        return false;
    }
    if (!fs_.restore_from(path, err)) return false;
    timeline_.clear();
    events_.clear();
    recover_jobs_from_fs_locked();
    dispatch_ready_tiles_locked();
    wakeup_loop();
    return true;
}

bool Scheduler::submit_job(
    const std::string& owner,
    const std::string& filename,
    const std::vector<uint8_t>& raw_image_bytes,
    img::ImageOp op,
    Priority priority,
    int tile_size,
    int64_t demo_delay_ms,
    uint64_t& out_job_id,
    std::string* err)
{
    img::Image decoded;
    if (!img::decode_image(raw_image_bytes.data(), raw_image_bytes.size(), decoded, err)) {
        return false;
    }

    if (tile_size < 16) tile_size = 16;
    if (tile_size > 512) tile_size = 512;
    if (demo_delay_ms < 0) demo_delay_ms = default_demo_delay_ms_.load();

    std::lock_guard<std::mutex> lk(mtx_);
    uint64_t jid = next_job_id_++;
    if (!persist_next_job_id_locked(err)) return false;

    std::string job_dir = "/jobs/" + std::to_string(jid);
    auto remove_submission = [&]() {
        fs_.unlink(job_dir + "/meta.json");
        fs_.unlink(job_dir + "/input.bin");
        fs_.rmdir(job_dir + "/tiles");
        fs_.rmdir(job_dir);
        fs_.flush();
    };
    if (!fs_.mkdir_p(job_dir + "/tiles", err)) {
        remove_submission();
        return false;
    }
    if (!fs_.write_file_atomic(job_dir + "/input.bin", raw_image_bytes, err)) {
        remove_submission();
        return false;
    }

    JobInfo job;
    job.job_id = jid;
    job.owner = owner;
    job.filename = filename.empty() ? "upload.png" : filename;
    job.op = op;
    job.priority = priority;
    job.width = decoded.width;
    job.height = decoded.height;
    job.tile_size = tile_size;
    job.demo_delay_ms = demo_delay_ms;
    job.status = JobStatus::PENDING;
    job.created_ms = common::now_ms();
    job.input_img = std::move(decoded);
    job.input_loaded = true;
    job.result_img.width = job.width;
    job.result_img.height = job.height;
    job.result_img.channels = 3;
    job.result_img.pixels.assign(static_cast<size_t>(job.width) * job.height * 3, 0);
    job.result_loaded = true;

    uint32_t tid = 0;
    for (int y = 0; y < job.height; y += tile_size) {
        int h = std::min(tile_size, job.height - y);
        for (int x = 0; x < job.width; x += tile_size) {
            int w = std::min(tile_size, job.width - x);
            TileInfo t;
            t.tile_id = tid++;
            t.x = x;
            t.y = y;
            t.w = w;
            t.h = h;
            t.status = TileStatus::PENDING;
            job.tiles.push_back(std::move(t));
        }
    }
    job.total_tiles = static_cast<uint32_t>(job.tiles.size());

    if (!persist_job_meta_locked(job, err)) {
        remove_submission();
        return false;
    }

    int64_t now = common::now_ms();
    for (const auto& t : job.tiles) {
        ReadyItem item{jid, t.tile_id, priority, now};
        if (priority == Priority::HIGH) high_queue_.push_back(item);
        else normal_queue_.push_back(item);
    }

    add_event_locked("JOB_SUBMITTED", jid, 0, 0, 0, priority_to_string(priority),
                     "User '" + owner + "' submitted Job #" + std::to_string(jid) +
                     " (" + std::to_string(job.width) + "x" + std::to_string(job.height) +
                     ", op=" + img::op_to_string(op) + ", tiles=" + std::to_string(job.total_tiles) +
                     ", prio=" + priority_to_string(priority) + ")");

    jobs_[jid] = std::move(job);
    out_job_id = jid;

    dispatch_ready_tiles_locked();
    wakeup_loop();
    return true;
}

bool Scheduler::pop_next_ready_locked(ReadyItem& out) {
    if (high_queue_.empty() && normal_queue_.empty()) return false;

    SchedPolicy pol = policy_.load();
    if (pol == SchedPolicy::PRIORITY_FIFO) {
        if (!high_queue_.empty()) {
            out = high_queue_.front();
            high_queue_.pop_front();
            return true;
        }
        out = normal_queue_.front();
        normal_queue_.pop_front();
        return true;
    }

    if (pol == SchedPolicy::AGING_PRIORITY) {
        int64_t now = common::now_ms();
        // Promote aged normal tiles to high priority queue if waiting >= threshold
        while (!normal_queue_.empty() && (now - normal_queue_.front().enqueued_ms >= aging_threshold_ms_)) {
            ReadyItem promoted = normal_queue_.front();
            normal_queue_.pop_front();
            high_queue_.push_back(promoted);
        }
        if (!high_queue_.empty()) {
            out = high_queue_.front();
            high_queue_.pop_front();
            return true;
        }
        out = normal_queue_.front();
        normal_queue_.pop_front();
        return true;
    }

    if (pol == SchedPolicy::FCFS) {
        if (high_queue_.empty()) {
            out = normal_queue_.front();
            normal_queue_.pop_front();
            return true;
        }
        if (normal_queue_.empty()) {
            out = high_queue_.front();
            high_queue_.pop_front();
            return true;
        }
        if (high_queue_.front().enqueued_ms <= normal_queue_.front().enqueued_ms) {
            out = high_queue_.front();
            high_queue_.pop_front();
        } else {
            out = normal_queue_.front();
            normal_queue_.pop_front();
        }
        return true;
    }

    // SJF: select tile whose job has fewest remaining incomplete tiles
    auto pick_best_idx = [&](const std::deque<ReadyItem>& q) -> size_t {
        size_t best = 0;
        uint32_t best_rem = UINT32_MAX;
        for (size_t i = 0; i < q.size(); ++i) {
            auto it = jobs_.find(q[i].job_id);
            uint32_t rem = (it != jobs_.end()) ? (it->second.total_tiles - it->second.completed_tiles) : UINT32_MAX;
            if (rem < best_rem) {
                best_rem = rem;
                best = i;
            }
        }
        return best;
    };

    if (high_queue_.empty()) {
        size_t idx = pick_best_idx(normal_queue_);
        out = normal_queue_[idx];
        normal_queue_.erase(normal_queue_.begin() + static_cast<ptrdiff_t>(idx));
        return true;
    }
    if (normal_queue_.empty()) {
        size_t idx = pick_best_idx(high_queue_);
        out = high_queue_[idx];
        high_queue_.erase(high_queue_.begin() + static_cast<ptrdiff_t>(idx));
        return true;
    }
    size_t hi = pick_best_idx(high_queue_);
    size_t ni = pick_best_idx(normal_queue_);
    auto hit = jobs_.find(high_queue_[hi].job_id);
    auto nit = jobs_.find(normal_queue_[ni].job_id);
    uint32_t hrem = (hit != jobs_.end()) ? (hit->second.total_tiles - hit->second.completed_tiles) : UINT32_MAX;
    uint32_t nrem = (nit != jobs_.end()) ? (nit->second.total_tiles - nit->second.completed_tiles) : UINT32_MAX;
    if (hrem <= nrem) {
        out = high_queue_[hi];
        high_queue_.erase(high_queue_.begin() + static_cast<ptrdiff_t>(hi));
    } else {
        out = normal_queue_[ni];
        normal_queue_.erase(normal_queue_.begin() + static_cast<ptrdiff_t>(ni));
    }
    return true;
}

void Scheduler::dispatch_ready_tiles_locked() {
    for (auto& w : workers_) {
        if (w.busy || w.ipc_fd < 0 || w.pid <= 0) continue;

        ReadyItem item;
        while (pop_next_ready_locked(item)) {
            auto jit = jobs_.find(item.job_id);
            if (jit == jobs_.end()) continue;
            JobInfo& job = jit->second;
            if (job.status != JobStatus::PENDING && job.status != JobStatus::RUNNING) continue;
            if (item.tile_id >= job.tiles.size()) continue;
            TileInfo& tile = job.tiles[item.tile_id];
            if (tile.status != TileStatus::PENDING) continue;
            if (!ensure_job_input_loaded_locked(job)) continue;

            int halo = img::op_halo_radius(job.op);
            int rx0 = std::max(0, tile.x - halo);
            int ry0 = std::max(0, tile.y - halo);
            int rx1 = std::min(job.width, tile.x + tile.w + halo);
            int ry1 = std::min(job.height, tile.y + tile.h + halo);
            int rw = rx1 - rx0;
            int rh = ry1 - ry0;

            std::vector<uint8_t> sub = img::extract_subrect(job.input_img, rx0, ry0, rw, rh);
            uint32_t attempt_id = next_attempt_id_++;
            int64_t now = common::now_ms();

            ipc::TileAssignHeader hdr{};
            hdr.job_id = job.job_id;
            hdr.tile_id = tile.tile_id;
            hdr.attempt_id = attempt_id;
            hdr.op = static_cast<uint32_t>(job.op);
            hdr.demo_delay_ms = static_cast<uint32_t>(job.demo_delay_ms);
            hdr.full_w = job.width;
            hdr.full_h = job.height;
            hdr.tile_x = tile.x;
            hdr.tile_y = tile.y;
            hdr.tile_w = tile.w;
            hdr.tile_h = tile.h;
            hdr.rx0 = rx0;
            hdr.ry0 = ry0;
            hdr.rw = rw;
            hdr.rh = rh;

            std::vector<uint8_t> msg(sizeof(hdr) + sub.size());
            std::memcpy(msg.data(), &hdr, sizeof(hdr));
            std::memcpy(msg.data() + sizeof(hdr), sub.data(), sub.size());

            if (!ipc::send_msg(w.ipc_fd, ipc::MsgType::ASSIGN_TILE, msg.data(), static_cast<uint32_t>(msg.size()))) {
                // Worker pipe broke; re-queue and recover worker
                if (item.priority == Priority::HIGH) high_queue_.push_front(item);
                else normal_queue_.push_front(item);
                handle_worker_dead_locked(w.slot_id, "IPC_SEND_FAILED");
                break;
            }

            if (job.status == JobStatus::PENDING) {
                job.status = JobStatus::RUNNING;
                if (job.started_ms == 0) job.started_ms = now;
            }

            tile.status = TileStatus::RUNNING;
            tile.active_attempt_id = attempt_id;
            tile.current_worker_pid = w.pid;

            TileAttempt att;
            att.attempt_id = attempt_id;
            att.worker_pid = w.pid;
            att.worker_slot = w.slot_id;
            att.dispatch_time_ms = now;
            att.status = "RUNNING";
            att.note = "Dispatched to worker PID " + std::to_string(w.pid);
            tile.attempts.push_back(std::move(att));

            w.busy = true;
            w.current_job_id = job.job_id;
            w.current_tile_id = tile.tile_id;
            w.current_attempt_id = attempt_id;
            w.dispatch_time_ms = now;

            TimelineSlice sl;
            sl.worker_slot = w.slot_id;
            sl.worker_pid = w.pid;
            sl.job_id = job.job_id;
            sl.tile_id = tile.tile_id;
            sl.attempt_id = attempt_id;
            sl.priority = job.priority;
            sl.start_ms = now;
            sl.status = "RUNNING";
            timeline_.push_back(std::move(sl));
            if (timeline_.size() > 2000) timeline_.erase(timeline_.begin());

            add_event_locked("TILE_DISPATCHED", job.job_id, tile.tile_id, attempt_id, w.pid,
                             priority_to_string(job.priority),
                             "Dispatched Job #" + std::to_string(job.job_id) + " Tile #" + std::to_string(tile.tile_id) +
                             " (attempt " + std::to_string(attempt_id) + ") to PID " + std::to_string(w.pid));
            persist_job_meta_locked(job);
            break;
        }
    }
}

void Scheduler::handle_worker_dead_locked(int slot_id, const std::string& reason) {
    WorkerSlot& w = workers_[static_cast<size_t>(slot_id)];
    int32_t dead_pid = w.pid;

    if (w.ipc_fd >= 0) {
        ::close(w.ipc_fd);
        w.ipc_fd = -1;
    }
    w.pid = -1;

    if (w.busy) {
        uint64_t jid = w.current_job_id;
        uint32_t tid = w.current_tile_id;
        uint32_t aid = w.current_attempt_id;
        int64_t now = common::now_ms();

        auto jit = jobs_.find(jid);
        if (jit != jobs_.end()) {
            JobInfo& job = jit->second;
            if (tid < job.tiles.size()) {
                TileInfo& tile = job.tiles[tid];
                for (auto& a : tile.attempts) {
                    if (a.attempt_id == aid && a.status == "RUNNING") {
                        a.status = "FAILED_WORKER_EXIT";
                        a.end_time_ms = now;
                        a.note = "Worker PID " + std::to_string(dead_pid) + " exited (" + reason + ")";
                    }
                }
                for (auto it = timeline_.rbegin(); it != timeline_.rend(); ++it) {
                    if (it->attempt_id == aid && it->status == "RUNNING") {
                        it->end_ms = now;
                        it->status = "FAILED";
                        break;
                    }
                }

                add_event_locked("WORKER_EXITED", jid, tid, aid, dead_pid, priority_to_string(job.priority),
                                 "Worker PID " + std::to_string(dead_pid) + " terminated (" + reason +
                                 ") while processing Job #" + std::to_string(jid) + " Tile #" + std::to_string(tid));

                if (tile.status == TileStatus::RUNNING && tile.active_attempt_id == aid) {
                    tile.status = TileStatus::PENDING;
                    tile.active_attempt_id = 0;
                    tile.current_worker_pid = 0;
                    ++tile.retry_count;

                    ReadyItem rq{jid, tid, job.priority, now};
                    // A retry is a new enqueue operation at the original priority.
                    if (job.priority == Priority::HIGH) high_queue_.push_back(rq);
                    else normal_queue_.push_back(rq);

                    add_event_locked("TILE_REQUEUED", jid, tid, aid, dead_pid, priority_to_string(job.priority),
                                     "Re-queued affected Tile #" + std::to_string(tid) + " of Job #" + std::to_string(jid) +
                                     " at " + priority_to_string(job.priority) + " priority (retry #" + std::to_string(tile.retry_count) + ")");
                }
            }
            persist_job_meta_locked(job);
        }
        w.busy = false;
        w.current_job_id = 0;
        w.current_tile_id = 0;
        w.current_attempt_id = 0;
    } else if (dead_pid > 0) {
        add_event_locked("WORKER_EXITED", 0, 0, 0, dead_pid, "",
                         "Idle worker PID " + std::to_string(dead_pid) + " exited (" + reason + ")");
    }

    // Spawn replacement worker to maintain pool size
    spawn_worker_in_slot(slot_id);
}

void Scheduler::handle_sigchld_and_dead_workers() {
    std::lock_guard<std::mutex> lk(mtx_);
    drain_pipe(sigchld_pipe_[0]);

    int status = 0;
    pid_t pid;
    // The server can also have an experiment child; reap only this pool's PIDs.
    for (size_t i = 0; i < workers_.size(); ++i) {
        if (workers_[i].pid <= 0) continue;
        pid = ::waitpid(workers_[i].pid, &status, WNOHANG);
        if (pid <= 0) continue;
        std::string reason = "EXIT";
        if (WIFSIGNALED(status)) {
            reason = std::string("SIGNAL_") + ::strsignal(WTERMSIG(status));
        } else if (WIFEXITED(status)) {
            reason = "EXIT_" + std::to_string(WEXITSTATUS(status));
        }
        handle_worker_dead_locked(static_cast<int>(i), reason);
    }
    dispatch_ready_tiles_locked();
}

void Scheduler::handle_worker_message_locked(int slot_id) {
    WorkerSlot& w = workers_[static_cast<size_t>(slot_id)];
    if (w.ipc_fd < 0) return;

    ipc::MsgType type{};
    std::vector<uint8_t> payload;
    if (!ipc::recv_msg(w.ipc_fd, type, payload)) {
        // EOF or error: reap PID if exited and recover
        int status = 0;
        std::string reason = "IPC_EOF";
        if (w.pid > 0) {
            pid_t r = ::waitpid(w.pid, &status, WNOHANG);
            if (r == w.pid) {
                if (WIFSIGNALED(status)) reason = std::string("SIGNAL_") + ::strsignal(WTERMSIG(status));
                else if (WIFEXITED(status)) reason = "EXIT_" + std::to_string(WEXITSTATUS(status));
            }
        }
        handle_worker_dead_locked(slot_id, reason);
        return;
    }

    if (type != ipc::MsgType::TILE_RESULT || payload.size() < sizeof(ipc::TileResultHeader)) {
        return;
    }

    ipc::TileResultHeader res{};
    std::memcpy(&res, payload.data(), sizeof(res));
    size_t expected = static_cast<size_t>(res.tile_w) * res.tile_h * 3;
    if (payload.size() != sizeof(res) + expected || res.status != 0) {
        return;
    }

    int64_t now = common::now_ms();
    w.busy = false;
    w.current_job_id = 0;
    w.current_tile_id = 0;
    w.current_attempt_id = 0;

    auto jit = jobs_.find(res.job_id);
    if (jit == jobs_.end()) return;
    JobInfo& job = jit->second;
    if (res.tile_id >= job.tiles.size()) return;
    TileInfo& tile = job.tiles[res.tile_id];

    // Strict validation: accept only matching active attempt and uncommitted tile
    if (tile.status != TileStatus::RUNNING || tile.active_attempt_id != res.attempt_id) {
        add_event_locked("STALE_RESULT_DISCARDED", res.job_id, res.tile_id, res.attempt_id, res.worker_pid,
                         priority_to_string(job.priority), "Discarded stale/duplicate tile result");
        return;
    }

    if (job.status == JobStatus::FAILED) {
        tile.status = TileStatus::PENDING;
        tile.active_attempt_id = 0;
        tile.current_worker_pid = 0;
        for (auto& a : tile.attempts) {
            if (a.attempt_id == res.attempt_id) {
                a.status = "CANCELLED_JOB_FAILED";
                a.end_time_ms = now;
                a.note = "Job failed during another tile's storage operation";
            }
        }
        for (auto& slice : timeline_) {
            if (slice.attempt_id == res.attempt_id) { slice.end_ms = now; slice.status = "FAILED"; }
        }
        persist_job_meta_locked(job);
        return;
    }

    const uint8_t* tile_rgb = payload.data() + sizeof(res);
    std::string tpath = "/jobs/" + std::to_string(job.job_id) + "/tiles/tile_" + std::to_string(tile.tile_id) + ".raw";
    std::string fs_err;
    if (!fs_.write_file_atomic(tpath, tile_rgb, expected, &fs_err)) {
        // Out of disk space or I/O error: do NOT mark tile complete!
        for (auto& a : tile.attempts) {
            if (a.attempt_id == res.attempt_id) {
                a.status = "FAILED_FS_WRITE";
                a.end_time_ms = now;
                a.note = "OSFS write failed: " + fs_err;
            }
        }
        tile.status = TileStatus::PENDING;
        tile.active_attempt_id = 0;
        tile.current_worker_pid = 0;
        job.status = JobStatus::FAILED;
        for (auto& slice : timeline_) {
            if (slice.attempt_id == res.attempt_id) { slice.end_ms = now; slice.status = "FAILED"; }
        }
        persist_job_meta_locked(job);
        add_event_locked("FS_WRITE_ERROR", job.job_id, tile.tile_id, res.attempt_id, res.worker_pid,
                         priority_to_string(job.priority), fs_err);
        return;
    }

    // Copy pixels into in-memory result buffer for live canvas preview
    if (job.result_loaded && job.result_img.valid()) {
        for (int row = 0; row < tile.h; ++row) {
            const uint8_t* src = tile_rgb + static_cast<size_t>(row) * tile.w * 3;
            uint8_t* dst = job.result_img.pixels.data() + (static_cast<size_t>(tile.y + row) * job.width + tile.x) * 3;
            std::memcpy(dst, src, static_cast<size_t>(tile.w) * 3);
        }
    }

    tile.status = TileStatus::COMPLETED;
    tile.active_attempt_id = 0;
    tile.current_worker_pid = 0;
    ++job.completed_tiles;
    ++w.completed_count;

    for (auto& a : tile.attempts) {
        if (a.attempt_id == res.attempt_id) {
            a.status = "SUCCEEDED";
            a.end_time_ms = now;
            a.note = "Committed to OSFS (" + std::to_string(res.elapsed_ms) + " ms)";
            break;
        }
    }
    for (auto it = timeline_.rbegin(); it != timeline_.rend(); ++it) {
        if (it->attempt_id == res.attempt_id) {
            it->end_ms = now;
            it->status = "SUCCEEDED";
            break;
        }
    }

    // Publish success only after tile bytes and metadata leave the write-back cache.
    if (!persist_job_meta_locked(job)) {
        job.status = JobStatus::FAILED;
        fs_.flush();
        return;
    }
    add_event_locked("TILE_COMMITTED", job.job_id, tile.tile_id, res.attempt_id, res.worker_pid,
                     priority_to_string(job.priority),
                     "PID " + std::to_string(res.worker_pid) + " committed Job #" + std::to_string(job.job_id) +
                     " Tile #" + std::to_string(tile.tile_id) + " (" +
                     std::to_string(job.completed_tiles) + "/" + std::to_string(job.total_tiles) + ")");

    finalize_job_if_complete_locked(job);
}

void Scheduler::monitor_loop() {
    while (running_) {
        std::vector<struct pollfd> pfds;
        std::vector<int> slot_for_pfd;
        std::vector<int32_t> pid_for_pfd;

        {
            std::lock_guard<std::mutex> lk(mtx_);
            pfds.push_back({sigchld_pipe_[0], POLLIN, 0});
            slot_for_pfd.push_back(-1);
            pid_for_pfd.push_back(-1);
            pfds.push_back({wakeup_pipe_[0], POLLIN, 0});
            slot_for_pfd.push_back(-2);
            pid_for_pfd.push_back(-1);

            for (const auto& w : workers_) {
                if (w.ipc_fd >= 0) {
                    pfds.push_back({w.ipc_fd, POLLIN, 0});
                    slot_for_pfd.push_back(w.slot_id);
                    pid_for_pfd.push_back(w.pid);
                }
            }
        }

        int rc = ::poll(pfds.data(), pfds.size(), 100);
        if (!running_) break;
        if (rc < 0) {
            if (errno == EINTR) continue;
            break;
        }

        bool need_sigchld = false;
        std::vector<size_t> ready_events;

        for (size_t i = 0; i < pfds.size(); ++i) {
            if (pfds[i].revents == 0) continue;
            if (slot_for_pfd[i] == -1) {
                need_sigchld = true;
            } else if (slot_for_pfd[i] == -2) {
                drain_pipe(wakeup_pipe_[0]);
            } else {
                ready_events.push_back(i);
            }
        }

        if (need_sigchld) {
            handle_sigchld_and_dead_workers();
        }
        if (!ready_events.empty()) {
            std::lock_guard<std::mutex> lk(mtx_);
            for (size_t index : ready_events) {
                int sid = slot_for_pfd[index];
                // SIGCHLD processing may have replaced this slot and reused its fd.
                if (workers_[sid].pid != pid_for_pfd[index] || workers_[sid].ipc_fd != pfds[index].fd) continue;
                handle_worker_message_locked(sid);
            }
            dispatch_ready_tiles_locked();
        } else {
            // Periodic check for aging promotion / pending dispatch
            std::lock_guard<std::mutex> lk(mtx_);
            dispatch_ready_tiles_locked();
        }
    }
}

bool Scheduler::kill_worker(int32_t pid, std::string* err) {
    std::lock_guard<std::mutex> lk(mtx_);
    for (const auto& w : workers_) {
        if (w.pid == pid && pid > 0) {
            if (::kill(pid, SIGKILL) != 0) {
                if (err) *err = std::string("kill failed: ") + std::strerror(errno);
                return false;
            }
            add_event_locked("ADMIN_KILL_WORKER", w.current_job_id, w.current_tile_id, w.current_attempt_id, pid, "",
                             "Admin sent SIGKILL to worker PID " + std::to_string(pid));
            wakeup_loop();
            return true;
        }
    }
    if (err) *err = "Worker PID not found";
    return false;
}

int Scheduler::cancel_job(uint64_t job_id, const std::string& requester, bool is_admin, std::string* err) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = jobs_.find(job_id);
    if (it == jobs_.end()) { if (err) *err = "Job not found"; return 404; }
    JobInfo& job = it->second;
    if (!is_admin && job.owner != requester) { if (err) *err = "Access denied"; return 403; }
    if (job.status == JobStatus::CANCELLED) return 200;
    if (job.status != JobStatus::PENDING && job.status != JobStatus::RUNNING) {
        if (err) *err = "Only pending or running jobs can be cancelled";
        return 409;
    }
    const int64_t now = common::now_ms();
    job.status = JobStatus::CANCELLED;
    job.completed_ms = now;
    auto remove_job = [job_id](std::deque<ReadyItem>& queue) {
        queue.erase(std::remove_if(queue.begin(), queue.end(), [job_id](const ReadyItem& item) {
            return item.job_id == job_id;
        }), queue.end());
    };
    remove_job(high_queue_);
    remove_job(normal_queue_);
    for (auto& tile : job.tiles) {
        if (tile.status == TileStatus::COMPLETED) continue;
        tile.status = TileStatus::CANCELLED;
        tile.active_attempt_id = 0;
        tile.current_worker_pid = 0;
        for (auto& attempt : tile.attempts) {
            if (attempt.status == "RUNNING") {
                attempt.status = "CANCELLED";
                attempt.end_time_ms = now;
                attempt.note = "Cancelled by " + requester;
            }
        }
    }
    for (auto& slice : timeline_) {
        if (slice.job_id == job_id && slice.status == "RUNNING") {
            slice.status = "CANCELLED";
            slice.end_ms = now;
        }
    }
    const bool saved = persist_job_meta_locked(job, err);
    // SIGCHLD recycles the affected slots; cancelled tiles never rejoin the queue.
    for (const auto& worker : workers_) {
        if (worker.busy && worker.current_job_id == job_id) ::kill(worker.pid, SIGKILL);
    }
    add_event_locked("JOB_CANCELLED", job_id, 0, 0, 0, priority_to_string(job.priority), "Cancelled by " + requester);
    wakeup_loop();
    return saved ? 200 : 500;
}

void Scheduler::set_policy(SchedPolicy p) {
    policy_.store(p);
    std::lock_guard<std::mutex> lk(mtx_);
    add_event_locked("POLICY_CHANGED", 0, 0, 0, 0, "", "Scheduling policy changed to " + policy_to_string(p));
    dispatch_ready_tiles_locked();
    wakeup_loop();
}

SchedPolicy Scheduler::get_policy() { return policy_.load(); }
void Scheduler::set_demo_delay_ms(int64_t delay_ms) { default_demo_delay_ms_.store(std::max<int64_t>(0, delay_ms)); }
int64_t Scheduler::get_demo_delay_ms() { return default_demo_delay_ms_.load(); }

static common::JsonValue job_summary_to_json(const JobInfo& j) {
    common::JsonValue o = common::JsonValue::object();
    o["job_id"] = j.job_id;
    o["owner"] = j.owner;
    o["filename"] = j.filename;
    o["op"] = img::op_to_string(j.op);
    o["priority"] = priority_to_string(j.priority);
    o["width"] = j.width;
    o["height"] = j.height;
    o["tile_size"] = j.tile_size;
    o["demo_delay_ms"] = j.demo_delay_ms;
    o["status"] = job_status_to_string(j.status);
    o["created_ms"] = j.created_ms;
    o["started_ms"] = j.started_ms;
    o["completed_ms"] = j.completed_ms;
    o["total_tiles"] = j.total_tiles;
    o["completed_tiles"] = j.completed_tiles;
    uint32_t retries = 0;
    for (const auto& t : j.tiles) retries += t.retry_count;
    o["total_retries"] = retries;
    return o;
}

common::JsonValue Scheduler::list_jobs_json(const std::string& owner_filter, bool is_admin) {
    std::lock_guard<std::mutex> lk(mtx_);
    common::JsonValue arr = common::JsonValue::array();
    for (auto it = jobs_.rbegin(); it != jobs_.rend(); ++it) {
        if (!is_admin && it->second.owner != owner_filter) continue;
        arr.push_back(job_summary_to_json(it->second));
    }
    return arr;
}

common::JsonValue Scheduler::get_job_json(uint64_t job_id, const std::string& requester, bool is_admin, bool* found, bool* forbidden) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = jobs_.find(job_id);
    if (it == jobs_.end()) {
        if (found) *found = false;
        return common::JsonValue(nullptr);
    }
    if (found) *found = true;
    if (!is_admin && it->second.owner != requester) {
        if (forbidden) *forbidden = true;
        return common::JsonValue(nullptr);
    }
    if (forbidden) *forbidden = false;

    const JobInfo& j = it->second;
    common::JsonValue o = job_summary_to_json(j);
    common::JsonValue tarr = common::JsonValue::array();
    for (const auto& t : j.tiles) {
        common::JsonValue tj = common::JsonValue::object();
        tj["tile_id"] = t.tile_id;
        tj["x"] = t.x;
        tj["y"] = t.y;
        tj["w"] = t.w;
        tj["h"] = t.h;
        tj["status"] = tile_status_to_string(t.status);
        tj["retry_count"] = t.retry_count;
        tj["active_attempt_id"] = t.active_attempt_id;
        tj["current_worker_pid"] = t.current_worker_pid;
        tj["attempt_count"] = static_cast<uint64_t>(t.attempts.size());
        tarr.push_back(std::move(tj));
    }
    o["tiles"] = std::move(tarr);
    return o;
}

common::JsonValue Scheduler::get_tile_history_json(uint64_t job_id, uint32_t tile_id, const std::string& requester, bool is_admin, bool* found, bool* forbidden) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = jobs_.find(job_id);
    if (it == jobs_.end() || tile_id >= it->second.tiles.size()) {
        if (found) *found = false;
        return common::JsonValue(nullptr);
    }
    if (found) *found = true;
    if (!is_admin && it->second.owner != requester) {
        if (forbidden) *forbidden = true;
        return common::JsonValue(nullptr);
    }
    if (forbidden) *forbidden = false;

    const TileInfo& t = it->second.tiles[tile_id];
    common::JsonValue o = common::JsonValue::object();
    o["job_id"] = job_id;
    o["tile_id"] = t.tile_id;
    o["x"] = t.x;
    o["y"] = t.y;
    o["w"] = t.w;
    o["h"] = t.h;
    o["status"] = tile_status_to_string(t.status);
    o["retry_count"] = t.retry_count;

    common::JsonValue aarr = common::JsonValue::array();
    for (const auto& a : t.attempts) {
        common::JsonValue aj = common::JsonValue::object();
        aj["attempt_id"] = a.attempt_id;
        aj["worker_pid"] = a.worker_pid;
        aj["worker_slot"] = a.worker_slot;
        aj["dispatch_time_ms"] = a.dispatch_time_ms;
        aj["end_time_ms"] = a.end_time_ms;
        aj["duration_ms"] = (a.end_time_ms > 0) ? (a.end_time_ms - a.dispatch_time_ms) : (common::now_ms() - a.dispatch_time_ms);
        aj["status"] = a.status;
        aj["note"] = a.note;
        aarr.push_back(std::move(aj));
    }
    o["attempts"] = std::move(aarr);

    common::JsonValue earr = common::JsonValue::array();
    for (const auto& ev : events_) {
        if (ev.job_id == job_id && ev.tile_id == tile_id) {
            common::JsonValue ej = common::JsonValue::object();
            ej["seq"] = ev.seq;
            ej["timestamp_ms"] = ev.timestamp_ms;
            ej["type"] = ev.type;
            ej["attempt_id"] = ev.attempt_id;
            ej["worker_pid"] = ev.worker_pid;
            ej["detail"] = ev.detail;
            earr.push_back(std::move(ej));
        }
    }
    o["events"] = std::move(earr);
    return o;
}

bool Scheduler::get_job_input_png(uint64_t job_id, const std::string& requester, bool is_admin, std::vector<uint8_t>& out_png, bool* forbidden) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = jobs_.find(job_id);
    if (it == jobs_.end()) return false;
    if (!is_admin && it->second.owner != requester) {
        if (forbidden) *forbidden = true;
        return false;
    }
    if (!ensure_job_input_loaded_locked(it->second)) return false;
    return img::encode_png(it->second.input_img, out_png);
}

bool Scheduler::get_job_result_png(uint64_t job_id, const std::string& requester, bool is_admin, std::vector<uint8_t>& out_png, bool* forbidden) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = jobs_.find(job_id);
    if (it == jobs_.end()) return false;
    if (!is_admin && it->second.owner != requester) {
        if (forbidden) *forbidden = true;
        return false;
    }
    std::string rpath = "/jobs/" + std::to_string(job_id) + "/result.png";
    return it->second.status == JobStatus::COMPLETED && fs_.read_file(rpath, out_png);
}

bool Scheduler::get_job_tile_png(uint64_t job_id, uint32_t tile_id, const std::string& requester, bool is_admin, std::vector<uint8_t>& out_png, bool* forbidden) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = jobs_.find(job_id);
    if (it == jobs_.end() || tile_id >= it->second.tiles.size()) return false;
    if (!is_admin && it->second.owner != requester) {
        if (forbidden) *forbidden = true;
        return false;
    }
    const TileInfo& t = it->second.tiles[tile_id];
    if (t.status != TileStatus::COMPLETED) return false;
    std::string tpath = "/jobs/" + std::to_string(job_id) + "/tiles/tile_" + std::to_string(tile_id) + ".raw";
    std::vector<uint8_t> raw;
    if (!fs_.read_file(tpath, raw) || raw.size() != static_cast<size_t>(t.w) * t.h * 3) return false;
    return img::encode_png_rect(t.w, t.h, raw.data(), out_png);
}

common::JsonValue Scheduler::get_admin_overview_json() {
    std::lock_guard<std::mutex> lk(mtx_);
    common::JsonValue root = common::JsonValue::object();
    root["now_ms"] = common::now_ms();
    root["policy"] = policy_to_string(policy_.load());
    root["demo_delay_ms"] = default_demo_delay_ms_.load();

    common::JsonValue jarr = common::JsonValue::array();
    for (auto it = jobs_.rbegin(); it != jobs_.rend(); ++it) {
        jarr.push_back(job_summary_to_json(it->second));
    }
    root["jobs"] = std::move(jarr);

    common::JsonValue hq = common::JsonValue::array();
    for (const auto& q : high_queue_) {
        common::JsonValue o = common::JsonValue::object();
        o["job_id"] = q.job_id;
        o["tile_id"] = q.tile_id;
        o["enqueued_ms"] = q.enqueued_ms;
        hq.push_back(std::move(o));
    }
    common::JsonValue nq = common::JsonValue::array();
    for (const auto& q : normal_queue_) {
        common::JsonValue o = common::JsonValue::object();
        o["job_id"] = q.job_id;
        o["tile_id"] = q.tile_id;
        o["enqueued_ms"] = q.enqueued_ms;
        nq.push_back(std::move(o));
    }
    root["high_queue"] = std::move(hq);
    root["normal_queue"] = std::move(nq);

    common::JsonValue warr = common::JsonValue::array();
    for (const auto& w : workers_) {
        common::JsonValue wo = common::JsonValue::object();
        wo["slot_id"] = w.slot_id;
        wo["pid"] = w.pid;
        wo["busy"] = w.busy;
        wo["current_job_id"] = w.current_job_id;
        wo["current_tile_id"] = w.current_tile_id;
        wo["current_attempt_id"] = w.current_attempt_id;
        wo["dispatch_time_ms"] = w.dispatch_time_ms;
        wo["completed_count"] = w.completed_count;
        warr.push_back(std::move(wo));
    }
    root["workers"] = std::move(warr);

    common::JsonValue tarr = common::JsonValue::array();
    size_t tstart = timeline_.size() > 160 ? timeline_.size() - 160 : 0;
    for (size_t i = tstart; i < timeline_.size(); ++i) {
        const auto& sl = timeline_[i];
        common::JsonValue so = common::JsonValue::object();
        so["worker_slot"] = sl.worker_slot;
        so["worker_pid"] = sl.worker_pid;
        so["job_id"] = sl.job_id;
        so["tile_id"] = sl.tile_id;
        so["attempt_id"] = sl.attempt_id;
        so["recovery_generation"] = 0;
        auto job_it = jobs_.find(sl.job_id);
        if (job_it != jobs_.end() && sl.tile_id < job_it->second.tiles.size()) {
            int generation = 0;
            for (const auto& attempt : job_it->second.tiles[sl.tile_id].attempts) {
                if (attempt.attempt_id == sl.attempt_id) break;
                ++generation;
            }
            so["recovery_generation"] = generation;
        }
        so["priority"] = priority_to_string(sl.priority);
        so["start_ms"] = sl.start_ms;
        so["end_ms"] = sl.end_ms;
        so["status"] = sl.status;
        tarr.push_back(std::move(so));
    }
    root["timeline"] = std::move(tarr);

    common::JsonValue earr = common::JsonValue::array();
    size_t estart = events_.size() > 120 ? events_.size() - 120 : 0;
    for (size_t i = events_.size(); i > estart; --i) {
        const auto& ev = events_[i - 1];
        common::JsonValue eo = common::JsonValue::object();
        eo["seq"] = ev.seq;
        eo["timestamp_ms"] = ev.timestamp_ms;
        eo["type"] = ev.type;
        eo["job_id"] = ev.job_id;
        eo["tile_id"] = ev.tile_id;
        eo["attempt_id"] = ev.attempt_id;
        eo["worker_pid"] = ev.worker_pid;
        eo["priority"] = ev.priority;
        eo["detail"] = ev.detail;
        earr.push_back(std::move(eo));
    }
    root["events"] = std::move(earr);

    return root;
}

} // namespace server
