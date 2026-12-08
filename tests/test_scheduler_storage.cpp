#include "server/scheduler.hpp"
#include <cstdlib>
#include <iostream>
#include <unistd.h>

#define REQUIRE(x) do { if (!(x)) { std::cerr << "FAILED line " << __LINE__ << ": " << #x << "\n"; std::exit(1); } } while (0)

int main() {
    const std::string path = "/tmp/scheduler_storage_" + std::to_string(::getpid()) + ".img";
    osfs::OSFileSystem fs;
    std::string error;
    REQUIRE(fs.format(path, 4, 64, &error));
    REQUIRE(fs.mount(path, 256, &error));
    server::Scheduler scheduler(fs, 4, 350);
    REQUIRE(scheduler.start());
    REQUIRE(fs.mkdir_p("/fill"));
    int n = 0;
    while (fs.info().free_inodes > 4) REQUIRE(fs.write_file_atomic("/fill/f" + std::to_string(n++), ""));
    // Enough inodes for next_job_id, job dir, tile dir and original image, but not metadata.
    std::string header = "P6\n64 64\n255\n";
    std::vector<uint8_t> input(header.begin(), header.end());
    input.resize(input.size() + 64 * 64 * 3, 120);
    uint64_t jid = 0;
    REQUIRE(!scheduler.submit_job("alice", "sample.ppm", input, img::ImageOp::GRAYSCALE,
        server::Priority::NORMAL, 64, 350, jid, &error));
    REQUIRE(jid == 0);
    REQUIRE(error.find("inode") != std::string::npos);
    REQUIRE(scheduler.list_jobs_json("alice", false).get("jobs").as_array().empty());
    REQUIRE(!fs.exists("/jobs/1"));
    REQUIRE(fs.info().free_inodes == 3); // Only the persistent ID counter was created.
    scheduler.stop();
    REQUIRE(fs.unmount());
    REQUIRE(fs.mount(path));
    REQUIRE(!fs.exists("/jobs/1"));
    fs.unmount();
    ::unlink(path.c_str());
    std::cout << "[PASS] Metadata ENOSPC rejects submission and reclaims its input/directories\n";
}
