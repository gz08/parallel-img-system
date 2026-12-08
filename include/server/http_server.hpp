#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include "osfs/fs.hpp"
#include "server/auth.hpp"
#include "server/scheduler.hpp"

namespace server {

class HttpServer {
public:
    HttpServer(
        uint16_t port,
        const std::string& web_dir,
        const std::string& backup_dir,
        osfs::OSFileSystem& fs,
        AuthManager& auth,
        Scheduler& sched);
    ~HttpServer();

    bool start();
    void stop();

private:
    uint16_t port_;
    std::string web_dir_;
    std::string backup_dir_;
    osfs::OSFileSystem& fs_;
    AuthManager& auth_;
    Scheduler& sched_;

    int listen_fd_ = -1;
    std::atomic<bool> running_{false};
    std::thread accept_thread_;
    std::mutex benchmark_mutex_;

    void accept_loop();
    void handle_client(int client_fd);
};

} // namespace server
