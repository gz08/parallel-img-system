#include "server/tcp_server.hpp"
#include "common/json.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <iomanip>
#include <netinet/in.h>
#include <sstream>
#include <sys/socket.h>
#include <unistd.h>

namespace server {

namespace {

static bool send_str(int fd, const std::string& s) {
    size_t sent = 0;
    while (sent < s.size()) {
        ssize_t n = ::send(fd, s.data() + sent, s.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

static bool send_bytes(int fd, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

static bool read_line(int fd, std::string& out) {
    out.clear();
    char c = 0;
    while (out.size() < 65536) {
        ssize_t n = ::recv(fd, &c, 1, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return !out.empty();
        if (c == '\n') return true;
        if (c != '\r') out.push_back(c);
    }
    return false;
}

static bool read_exact(int fd, std::vector<uint8_t>& buf, size_t len) {
    buf.resize(len);
    size_t got = 0;
    while (got < len) {
        ssize_t n = ::recv(fd, buf.data() + got, len - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

} // namespace

TcpServer::TcpServer(uint16_t port, osfs::OSFileSystem& fs, AuthManager& auth, Scheduler& sched)
    : port_(port), fs_(fs), auth_(auth), sched_(sched) {}

TcpServer::~TcpServer() {
    stop();
}

bool TcpServer::start() {
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_fd_ < 0) return false;

    int opt = 1;
    ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port_);
    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    if (::listen(listen_fd_, 64) != 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    running_ = true;
    accept_thread_ = std::thread(&TcpServer::accept_loop, this);
    return true;
}

void TcpServer::stop() {
    if (!running_.exchange(false)) return;
    if (listen_fd_ >= 0) {
        ::shutdown(listen_fd_, SHUT_RDWR);
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (accept_thread_.joinable()) accept_thread_.join();
}

void TcpServer::accept_loop() {
    while (running_) {
        sockaddr_in cli{};
        socklen_t len = sizeof(cli);
        int cfd = ::accept4(listen_fd_, reinterpret_cast<sockaddr*>(&cli), &len, SOCK_CLOEXEC);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        std::thread([this, cfd]() {
            handle_client(cfd);
            ::close(cfd);
        }).detach();
    }
}

void TcpServer::handle_client(int fd) {
    SessionInfo sess;
    bool logged_in = false;
    std::string line;

    send_str(fd, "OK ParallelImgOS TCP Protocol v1.0\n");

    while (read_line(fd, line)) {
        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;
        if (cmd.empty()) continue;

        if (cmd == "QUIT") {
            send_str(fd, "OK Bye\n");
            break;
        }

        if (cmd == "LOGIN") {
            std::string u, p;
            iss >> u >> p;
            if (auth_.login(u, p, sess)) {
                logged_in = true;
                send_str(fd, "OK " + sess.username + " " + sess.role + " " + sess.token + "\n");
            } else {
                send_str(fd, "ERR Invalid credentials\n");
            }
            continue;
        }

        if (!logged_in) {
            send_str(fd, "ERR Login required\n");
            continue;
        }
        bool is_admin = (sess.role == "admin");

        if (cmd == "SUBMIT") {
            // SUBMIT <op> <priority> <tile_size> <delay_ms> <filename> <byte_len>
            std::string op_s, prio_s, fname;
            int tile_size = 64;
            int64_t delay_ms = 0;
            size_t byte_len = 0;
            if (!(iss >> op_s >> prio_s >> tile_size >> delay_ms >> std::quoted(fname) >> byte_len) || byte_len == 0 || byte_len > 32u * 1024u * 1024u) {
                send_str(fd, "ERR Invalid SUBMIT syntax\n");
                continue;
            }
            std::vector<uint8_t> raw;
            if (!read_exact(fd, raw, byte_len)) break;

            img::ImageOp op;
            Priority prio;
            if (!img::parse_op(op_s, op) || !parse_priority(prio_s, prio)) {
                send_str(fd, "ERR Unknown op or priority\n");
                continue;
            }
            uint64_t jid = 0;
            std::string err;
            if (!sched_.submit_job(sess.username, fname, raw, op, prio, tile_size, delay_ms, jid, &err)) {
                send_str(fd, "ERR " + err + "\n");
                continue;
            }
            send_str(fd, "OK " + std::to_string(jid) + "\n");
        } else if (cmd == "LIST_JOBS") {
            std::string json_s = sched_.list_jobs_json(sess.username, is_admin).dump();
            send_str(fd, "OK " + json_s + "\n");
        } else if (cmd == "CANCEL_JOB") {
            uint64_t jid = 0; iss >> jid;
            std::string error;
            int code = sched_.cancel_job(jid, sess.username, is_admin, &error);
            send_str(fd, code == 200 ? "OK CANCELLED\n" : "ERR " + error + "\n");
        } else if (cmd == "JOB_STATUS") {
            uint64_t jid = 0;
            iss >> jid;
            bool found = false, forbidden = false;
            auto j = sched_.get_job_json(jid, sess.username, is_admin, &found, &forbidden);
            if (!found) send_str(fd, "ERR Job not found\n");
            else if (forbidden) send_str(fd, "ERR Forbidden\n");
            else send_str(fd, "OK " + j.dump() + "\n");
        } else if (cmd == "TILE_HISTORY") {
            uint64_t jid = 0;
            uint32_t tid = 0;
            iss >> jid >> tid;
            bool found = false, forbidden = false;
            auto h = sched_.get_tile_history_json(jid, tid, sess.username, is_admin, &found, &forbidden);
            if (!found) send_str(fd, "ERR Tile not found\n");
            else if (forbidden) send_str(fd, "ERR Forbidden\n");
            else send_str(fd, "OK " + h.dump() + "\n");
        } else if (cmd == "DOWNLOAD") {
            uint64_t jid = 0;
            iss >> jid;
            std::vector<uint8_t> png;
            bool forbidden = false;
            if (!sched_.get_job_result_png(jid, sess.username, is_admin, png, &forbidden)) {
                send_str(fd, forbidden ? "ERR Forbidden\n" : "ERR Result not ready\n");
            } else {
                send_str(fd, "OK " + std::to_string(png.size()) + "\n");
                send_bytes(fd, png.data(), png.size());
            }
        } else if (cmd == "FS_STAT") {
            auto fi = fs_.info();
            common::JsonValue o = common::JsonValue::object();
            o["total_blocks"] = fi.total_blocks;
            o["free_blocks"] = fi.free_blocks;
            o["total_inodes"] = fi.total_inodes;
            o["free_inodes"] = fi.free_inodes;
            o["cache_hit_rate"] = fi.cache.hit_rate();
            send_str(fd, "OK " + o.dump() + "\n");
        } else if (cmd == "ADMIN_OVERVIEW") {
            if (!is_admin) { send_str(fd, "ERR Admin required\n"); continue; }
            send_str(fd, "OK " + sched_.get_admin_overview_json().dump() + "\n");
        } else if (cmd == "KILL_WORKER") {
            if (!is_admin) { send_str(fd, "ERR Admin required\n"); continue; }
            int32_t pid = 0;
            iss >> pid;
            std::string err;
            if (!sched_.kill_worker(pid, &err)) send_str(fd, "ERR " + err + "\n");
            else send_str(fd, "OK Killed PID " + std::to_string(pid) + "\n");
        } else if (cmd == "FS_LS") {
            if (!is_admin) { send_str(fd, "ERR Admin required\n"); continue; }
            std::string p = "/";
            iss >> p;
            std::vector<osfs::DirEntryInfo> list;
            std::string err;
            if (!fs_.list_dir(p, list, &err)) { send_str(fd, "ERR " + err + "\n"); continue; }
            common::JsonValue arr = common::JsonValue::array();
            for (const auto& e : list) {
                common::JsonValue eo = common::JsonValue::object();
                eo["name"] = e.name;
                eo["inode"] = e.inode_id;
                eo["type"] = (e.type == osfs::INODE_DIR ? "dir" : "file");
                eo["size"] = e.size;
                arr.push_back(std::move(eo));
            }
            send_str(fd, "OK " + arr.dump() + "\n");
        } else {
            send_str(fd, "ERR Unknown command\n");
        }
    }
}

} // namespace server
