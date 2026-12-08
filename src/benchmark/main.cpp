#include "server/scheduler.hpp"
#include "common/crc32.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <thread>

using common::JsonValue;

static img::Image make_image(int width, int height) {
    img::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.resize(static_cast<size_t>(width) * height * 3);
    for (size_t i = 0; i < image.pixels.size(); ++i) image.pixels[i] = static_cast<uint8_t>((i * 17 + i / 97 * 31) & 255);
    return image;
}

static JsonValue run_policy(const std::string& directory, server::SchedPolicy policy) {
    osfs::OSFileSystem fs;
    std::string error;
    if (!fs.format(directory + "/" + server::policy_to_string(policy) + ".img", 8, 512, &error) ||
        !fs.mount(directory + "/" + server::policy_to_string(policy) + ".img", 256, &error)) throw std::runtime_error(error);
    server::Scheduler scheduler(fs, 4, 0);
    if (!fs.mkdir_p("/system", &error) || !fs.mkdir_p("/jobs", &error)) throw std::runtime_error(error);
    scheduler.set_policy(policy);
    std::vector<img::Image> sources{make_image(256, 256), make_image(256, 192), make_image(192, 128), make_image(256, 128)};
    std::vector<uint64_t> ids;
    for (size_t i = 0; i < sources.size(); ++i) {
        std::vector<uint8_t> png;
        if (!img::encode_png(sources[i], png)) throw std::runtime_error("Cannot encode experiment image");
        uint64_t jid = 0;
        // Stage an identical ready batch before starting any workers for every policy.
        if (!scheduler.submit_job("experiment", "input_" + std::to_string(i) + ".png", png,
                img::ImageOp::GAUSSIAN_BLUR, i < 2 ? server::Priority::NORMAL : server::Priority::HIGH,
                64, 0, jid, &error)) throw std::runtime_error(error);
        ids.push_back(jid);
    }
    int64_t release = common::now_ms();
    if (!scheduler.start()) throw std::runtime_error("Cannot start experiment workers");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (true) {
        bool done = true;
        for (auto jid : ids) {
            auto job = scheduler.get_job_json(jid, "experiment", true);
            if (job.get("status").as_string() == "FAILED") throw std::runtime_error("Experiment ran out of storage");
            done = done && job.get("status").as_string() == "COMPLETED";
        }
        if (done) break;
        if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error("Experiment timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    JsonValue row = JsonValue::object();
    row["policy"] = server::policy_to_string(policy);
    JsonValue jobs = JsonValue::array();
    std::set<int64_t> pids;
    double high_wait = 0, normal_wait = 0, high_turn = 0, normal_turn = 0;
    int high_tiles = 0, normal_tiles = 0;
    int64_t finish = release;
    for (size_t i = 0; i < ids.size(); ++i) {
        auto job = scheduler.get_job_json(ids[i], "experiment", true);
        int64_t first_dispatch = INT64_MAX;
        for (const auto& tile : job.get("tiles").as_array()) {
            auto history = scheduler.get_tile_history_json(ids[i], static_cast<uint32_t>(tile.get("tile_id").as_int()), "experiment", true);
            const auto& attempt = history.get("attempts").as_array().front();
            int64_t dispatched = attempt.get("dispatch_time_ms").as_int();
            first_dispatch = std::min(first_dispatch, dispatched);
            pids.insert(attempt.get("worker_pid").as_int());
            if (i < 2) { normal_wait += dispatched - release; ++normal_tiles; }
            else { high_wait += dispatched - release; ++high_tiles; }
        }
        int64_t completed = job.get("completed_ms").as_int();
        finish = std::max(finish, completed);
        if (i < 2) normal_turn += completed - release; else high_turn += completed - release;
        std::vector<uint8_t> result;
        img::Image actual;
        auto expected = img::apply_filter_full(img::ImageOp::GAUSSIAN_BLUR, sources[i]);
        if (!scheduler.get_job_result_png(ids[i], "experiment", true, result) ||
            !img::decode_image(result.data(), result.size(), actual) || expected.pixels != actual.pixels) {
            throw std::runtime_error("Actual result differs from serial reference");
        }
        JsonValue summary = JsonValue::object();
        summary["job_id"] = ids[i];
        summary["priority"] = i < 2 ? "normal" : "high";
        summary["status"] = "COMPLETED";
        summary["total_tiles"] = job.get("total_tiles");
        summary["wait_ms"] = first_dispatch - release;
        summary["turnaround_ms"] = completed - release;
        jobs.push_back(std::move(summary));
    }
    row["high_avg_wait_ms"] = high_wait / high_tiles;
    row["normal_avg_wait_ms"] = normal_wait / normal_tiles;
    row["high_avg_turnaround_ms"] = high_turn / 2;
    row["normal_avg_turnaround_ms"] = normal_turn / 2;
    row["makespan_ms"] = finish - release;
    row["total_tiles"] = high_tiles + normal_tiles;
    row["completed_tiles"] = high_tiles + normal_tiles;
    row["pixels_verified"] = true;
    row["jobs"] = std::move(jobs);
    JsonValue worker_pids = JsonValue::array();
    // Include every real pool member even when one receives no tile on a short run.
    auto overview = scheduler.get_admin_overview_json();
    for (const auto& worker : overview.get("workers").as_array()) pids.insert(worker.get("pid").as_int());
    for (int64_t pid : pids) worker_pids.push_back(pid);
    row["worker_pids"] = std::move(worker_pids);
    scheduler.stop();
    fs.unmount();
    return row;
}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    try {
        std::filesystem::create_directories(argv[1]);
        JsonValue report = JsonValue::object();
        report["mode"] = "real";
        report["workers"] = 4;
        report["demo_delay_ms"] = 0;
        report["tile_size"] = 64;
        report["operation"] = "gaussian_blur";
        report["arrival"] = "same_ready_batch";
        report["aging_threshold_ms"] = 3000;
        report["created_ms"] = common::now_ms();
        JsonValue rows = JsonValue::array();
        for (auto policy : {server::SchedPolicy::PRIORITY_FIFO, server::SchedPolicy::FCFS, server::SchedPolicy::SJF, server::SchedPolicy::AGING_PRIORITY}) {
            rows.push_back(run_policy(argv[1], policy));
        }
        report["results"] = std::move(rows);
        std::ofstream output(std::string(argv[1]) + "/report.json");
        output << report.dump(2);
        return output.good() ? 0 : 1;
    } catch (const std::exception& ex) {
        std::cerr << "Experiment failed: " << ex.what() << '\n';
        return 1;
    }
}
