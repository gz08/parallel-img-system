#pragma once
#include <atomic>
#include <cstdint>
#include <thread>
#include "osfs/fs.hpp"
#include "server/auth.hpp"
#include "server/scheduler.hpp"

namespace server {

class TcpServer {
public:
    TcpServer(uint16_t port, osfs::OSFileSystem& fs, AuthManager& auth, Scheduler& sched);
    ~TcpServer();

    bool start();
    void stop();

private:
    uint16_t port_;
    osfs::OSFileSystem& fs_;
    AuthManager& auth_;
    Scheduler& sched_;

    int listen_fd_ = -1;
    std::atomic<bool> running_{false};
    std::thread accept_thread_;

    void accept_loop();
    void handle_client(int client_fd);
};

} // namespace server
