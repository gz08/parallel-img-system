#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "common/json.hpp"
#include "img/image.hpp"
#include "osfs/fs.hpp"

namespace server {

enum class Priority : int {
    NORMAL = 0,
    HIGH = 1,
};

enum class SchedPolicy : int {
    PRIORITY_FIFO = 0,
    FCFS = 1,
    SJF = 2,
    AGING_PRIORITY = 3,
};

enum class TileStatus : int {
    PENDING = 0,
    RUNNING = 1,
    COMPLETED = 2,
    CANCELLED = 3,
};

enum class JobStatus : int {
    PENDING = 0,
    RUNNING = 1,
    COMPLETED = 2,
    FAILED = 3,
    CANCELLED = 4,
};

struct TileAttempt {
    uint32_t attempt_id = 0;
    int32_t  worker_pid = 0;
    int      worker_slot = -1;
    int64_t  dispatch_time_ms = 0;
    int64_t  end_time_ms = 0;
    std::string status; // RUNNING, SUCCEEDED, FAILED_WORKER_EXIT
    std::string note;
};

struct TileInfo {
    uint32_t tile_id = 0;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    TileStatus status = TileStatus::PENDING;
    uint32_t retry_count = 0;
    uint32_t active_attempt_id = 0;
    int32_t current_worker_pid = 0;
    std::vector<TileAttempt> attempts;
};

struct JobInfo {
    uint64_t job_id = 0;
    std::string owner;
    std::string filename;
    img::ImageOp op = img::ImageOp::GRAYSCALE;
    Priority priority = Priority::NORMAL;
    int width = 0;
    int height = 0;
    int tile_size = 64;
    int64_t demo_delay_ms = 0;
    JobStatus status = JobStatus::PENDING;
    int64_t created_ms = 0;
    int64_t started_ms = 0;
    int64_t completed_ms = 0;
    uint32_t total_tiles = 0;
    uint32_t completed_tiles = 0;
    std::vector<TileInfo> tiles;

    img::Image input_img;
    img::Image result_img;
    bool input_loaded = false;
    bool result_loaded = false;
};

struct ReadyItem {
    uint64_t job_id = 0;
    uint32_t tile_id = 0;
    Priority priority = Priority::NORMAL;
    int64_t enqueued_ms = 0;
};

struct WorkerSlot {
    int slot_id = 0;
    int32_t pid = -1;
    int ipc_fd = -1;
    bool busy = false;
    uint64_t current_job_id = 0;
    uint32_t current_tile_id = 0;
    uint32_t current_attempt_id = 0;
    int64_t dispatch_time_ms = 0;
    uint64_t completed_count = 0;
};

struct TimelineSlice {
    int worker_slot = 0;
    int32_t worker_pid = 0;
    uint64_t job_id = 0;
    uint32_t tile_id = 0;
    uint32_t attempt_id = 0;
    Priority priority = Priority::NORMAL;
    int64_t start_ms = 0;
    int64_t end_ms = 0;
    std::string status; // RUNNING, SUCCEEDED, FAILED
};

struct SchedEvent {
    uint64_t seq = 0;
    int64_t timestamp_ms = 0;
    std::string type;
    uint64_t job_id = 0;
    uint32_t tile_id = 0;
    uint32_t attempt_id = 0;
    int32_t worker_pid = 0;
    std::string priority;
    std::string detail;
};


std::string priority_to_string(Priority p);
bool parse_priority(const std::string& s, Priority& out);
std::string policy_to_string(SchedPolicy p);
bool parse_policy(const std::string& s, SchedPolicy& out);
std::string tile_status_to_string(TileStatus s);
std::string job_status_to_string(JobStatus s);

class Scheduler {
public:
    Scheduler(osfs::OSFileSystem& fs, int num_workers = 4, int64_t default_demo_delay_ms = 350);
    ~Scheduler();

    bool start();
    void stop();

    bool submit_job(
        const std::string& owner,
        const std::string& filename,
        const std::vector<uint8_t>& raw_image_bytes,
        img::ImageOp op,
        Priority priority,
        int tile_size,
        int64_t demo_delay_ms,
        uint64_t& out_job_id,
        std::string* err = nullptr);

    common::JsonValue list_jobs_json(const std::string& owner_filter, bool is_admin);
    common::JsonValue get_job_json(uint64_t job_id, const std::string& requester, bool is_admin, bool* found = nullptr, bool* forbidden = nullptr);
    common::JsonValue get_tile_history_json(uint64_t job_id, uint32_t tile_id, const std::string& requester, bool is_admin, bool* found = nullptr, bool* forbidden = nullptr);

    bool get_job_input_png(uint64_t job_id, const std::string& requester, bool is_admin, std::vector<uint8_t>& out_png, bool* forbidden = nullptr);
    bool get_job_result_png(uint64_t job_id, const std::string& requester, bool is_admin, std::vector<uint8_t>& out_png, bool* forbidden = nullptr);
    bool get_job_tile_png(uint64_t job_id, uint32_t tile_id, const std::string& requester, bool is_admin, std::vector<uint8_t>& out_png, bool* forbidden = nullptr);

    common::JsonValue get_admin_overview_json();
    bool kill_worker(int32_t pid, std::string* err = nullptr);
    // HTTP-style result: 200, 403, 404, 409 or 500.
    int cancel_job(uint64_t job_id, const std::string& requester, bool is_admin, std::string* err = nullptr);

    void set_policy(SchedPolicy p);
    SchedPolicy get_policy();
    void set_demo_delay_ms(int64_t delay_ms);
    int64_t get_demo_delay_ms();

    // Restore only while idle, under the same lock used for submission and commit.
    bool restore_backup(const std::string& path, std::string* err = nullptr, bool* busy = nullptr);

private:
    osfs::OSFileSystem& fs_;
    int num_workers_;
    std::atomic<int64_t> default_demo_delay_ms_;
    std::atomic<SchedPolicy> policy_{SchedPolicy::PRIORITY_FIFO};

    std::mutex mtx_;
    std::map<uint64_t, JobInfo> jobs_;
    std::deque<ReadyItem> high_queue_;
    std::deque<ReadyItem> normal_queue_;
    std::vector<WorkerSlot> workers_;
    std::vector<TimelineSlice> timeline_;
    std::deque<SchedEvent> events_;

    uint64_t next_job_id_ = 1;
    uint32_t next_attempt_id_ = 1;
    uint64_t next_event_seq_ = 1;
    int64_t aging_threshold_ms_ = 3000;

    int sigchld_pipe_[2] = {-1, -1};
    int wakeup_pipe_[2] = {-1, -1};
    std::atomic<bool> running_{false};
    std::thread monitor_thread_;

    void wakeup_loop();
    void monitor_loop();

    bool spawn_worker_in_slot(int slot_id);
    void handle_sigchld_and_dead_workers();
    void handle_worker_dead_locked(int slot_id, const std::string& reason);
    void handle_worker_message_locked(int slot_id);
    void dispatch_ready_tiles_locked();
    bool pop_next_ready_locked(ReadyItem& out);

    void add_event_locked(const std::string& type, uint64_t job_id, uint32_t tile_id, uint32_t attempt_id, int32_t pid, const std::string& prio, const std::string& detail);
    bool persist_job_meta_locked(const JobInfo& job, std::string* err = nullptr);
    bool persist_next_job_id_locked(std::string* err = nullptr);
    void recover_jobs_from_fs_locked();
    bool ensure_job_input_loaded_locked(JobInfo& job);
    void finalize_job_if_complete_locked(JobInfo& job);
};

} // namespace server
