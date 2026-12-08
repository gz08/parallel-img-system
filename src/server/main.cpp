#include "osfs/fs.hpp"
#include "server/auth.hpp"
#include "server/scheduler.hpp"
#include "server/http_server.hpp"
#include "server/tcp_server.hpp"
#include <atomic>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <string>
#include <unistd.h>

static std::atomic<bool> g_stop{false};

static void on_sig(int) {
    g_stop = true;
}

int main(int argc, char** argv) {
    std::string disk_path = "./data/disk.img";
    std::string backup_dir = "./data/backups";
    std::string web_dir = "./web";
    uint32_t disk_mb = 64;
    size_t cache_blocks = 256;
    int workers = 4;
    uint16_t http_port = 8080;
    uint16_t tcp_port = 9090;
    int64_t demo_delay_ms = 350;
    bool force_format = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto next_val = [&](const char* flag) -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << flag << "\n";
                std::exit(1);
            }
            return argv[++i];
        };
        if (arg == "--disk") disk_path = next_val("--disk");
        else if (arg == "--backup-dir") backup_dir = next_val("--backup-dir");
        else if (arg == "--web-dir") web_dir = next_val("--web-dir");
        else if (arg == "--disk-mb") disk_mb = static_cast<uint32_t>(std::stoul(next_val("--disk-mb")));
        else if (arg == "--cache-blocks") cache_blocks = static_cast<size_t>(std::stoul(next_val("--cache-blocks")));
        else if (arg == "--workers") workers = std::stoi(next_val("--workers"));
        else if (arg == "--http-port") http_port = static_cast<uint16_t>(std::stoul(next_val("--http-port")));
        else if (arg == "--tcp-port") tcp_port = static_cast<uint16_t>(std::stoul(next_val("--tcp-port")));
        else if (arg == "--demo-delay-ms") demo_delay_ms = std::stoll(next_val("--demo-delay-ms"));
        else if (arg == "--format") force_format = true;
        else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: imgserver [options]\n"
                      << "  --disk <path>         OSFS backing disk file (default ./data/disk.img)\n"
                      << "  --disk-mb <MB>        Format size in MB if disk missing (default 64)\n"
                      << "  --cache-blocks <N>    LRU block cache capacity (default 256)\n"
                      << "  --workers <N>         Number of worker processes >= 4 (default 4)\n"
                      << "  --http-port <port>    Web dashboard & REST port (default 8080)\n"
                      << "  --tcp-port <port>     Native C++ client TCP port (default 9090)\n"
                      << "  --demo-delay-ms <ms>  Default per-tile delay for demo (default 350)\n"
                      << "  --web-dir <dir>       Static web assets directory (default ./web)\n"
                      << "  --backup-dir <dir>    Disk backup directory (default ./data/backups)\n"
                      << "  --format              Force reformat OSFS disk image\n";
            return 0;
        }
    }

    namespace stdfs = std::filesystem;
    stdfs::path dp(disk_path);
    if (dp.has_parent_path()) stdfs::create_directories(dp.parent_path());
    stdfs::create_directories(backup_dir);

    osfs::OSFileSystem fs;
    std::string err;
    if (force_format || !stdfs::exists(disk_path)) {
        std::cout << "[OSFS] Formatting new disk image at " << disk_path << " (" << disk_mb << " MB)...\n";
        if (!fs.format(disk_path, disk_mb, 4096, &err)) {
            std::cerr << "[OSFS] Format failed: " << err << "\n";
            return 1;
        }
    }

    if (!fs.mount(disk_path, cache_blocks, &err)) {
        std::cerr << "[OSFS] Mount failed: " << err << "\n";
        return 1;
    }
    fs.set_trace_recording(true);
    std::cout << "[OSFS] Mounted " << disk_path << " (cache=" << cache_blocks << " blocks)\n";

    server::AuthManager auth(fs);
    auth.init_default_users();

    server::Scheduler sched(fs, workers, demo_delay_ms);
    if (!sched.start()) {
        std::cerr << "[Scheduler] Failed to start worker pool\n";
        return 1;
    }
    std::cout << "[Scheduler] Started " << workers << " worker processes (demo_delay=" << demo_delay_ms << " ms)\n";

    server::HttpServer http(http_port, web_dir, backup_dir, fs, auth, sched);
    if (!http.start()) {
        std::cerr << "[HTTP] Failed to bind port " << http_port << "\n";
        return 1;
    }
    std::cout << "[HTTP] Dashboard & API listening on http://0.0.0.0:" << http_port << "\n";

    server::TcpServer tcp(tcp_port, fs, auth, sched);
    if (!tcp.start()) {
        std::cerr << "[TCP] Failed to bind port " << tcp_port << "\n";
        return 1;
    }
    std::cout << "[TCP] Native client server listening on port " << tcp_port << "\n";
    std::cout << "[Accounts] Demo users: alice/alice123 (user), bob/bob123 (user), admin/admin123 (admin)\n";
    std::cout.flush();

    std::signal(SIGINT, on_sig);
    std::signal(SIGTERM, on_sig);

    while (!g_stop) {
        ::usleep(200000);
    }

    std::cout << "\n[Server] Shutting down cleanly...\n";
    tcp.stop();
    http.stop();
    sched.stop();
    fs.unmount();
    std::cout << "[Server] Unmounted OSFS cleanly. Bye.\n";
    return 0;
}
