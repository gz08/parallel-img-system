#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <string>
#include <thread>
#include <chrono>
#include <vector>
#include "common/json.hpp"

namespace {

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket invalid_socket = INVALID_SOCKET;
void close_socket(Socket fd) { ::closesocket(fd); }
bool interrupted() { return ::WSAGetLastError() == WSAEINTR; }
constexpr int send_flags = 0;
#else
using Socket = int;
constexpr Socket invalid_socket = -1;
void close_socket(Socket fd) { ::close(fd); }
bool interrupted() { return errno == EINTR; }
constexpr int send_flags = MSG_NOSIGNAL;
#endif

bool send_str(Socket fd, const std::string& s) {
    size_t sent = 0;
    while (sent < s.size()) {
        auto n = ::send(fd, s.data() + sent, static_cast<int>(s.size() - sent), send_flags);
        if (n < 0) { if (interrupted()) continue; return false; }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool send_bytes(Socket fd, const uint8_t* p, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        auto n = ::send(fd, reinterpret_cast<const char*>(p + sent), static_cast<int>(len - sent), send_flags);
        if (n < 0) { if (interrupted()) continue; return false; }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool read_line(Socket fd, std::string& out) {
    out.clear();
    char c = 0;
    while (out.size() < 1024 * 1024) {
        auto n = ::recv(fd, &c, 1, 0);
        if (n < 0) { if (interrupted()) continue; return false; }
        if (n == 0) return !out.empty();
        if (c == '\n') return true;
        if (c != '\r') out.push_back(c);
    }
    return false;
}

bool read_exact(Socket fd, std::vector<uint8_t>& buf, size_t len) {
    buf.resize(len);
    size_t got = 0;
    while (got < len) {
        auto n = ::recv(fd, reinterpret_cast<char*>(buf.data() + got), static_cast<int>(len - got), 0);
        if (n < 0) { if (interrupted()) continue; return false; }
        if (n == 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

Socket connect_tcp(const std::string& host, uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    std::string pstr = std::to_string(port);
    if (::getaddrinfo(host.c_str(), pstr.c_str(), &hints, &res) != 0) return invalid_socket;
    Socket fd = invalid_socket;
    for (addrinfo* p = res; p; p = p->ai_next) {
        fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd == invalid_socket) continue;
        if (::connect(fd, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
        close_socket(fd);
        fd = invalid_socket;
    }
    ::freeaddrinfo(res);
    return fd;
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    out.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    return !out.empty();
}

bool write_file_bytes(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return ofs.good();
}

void print_help() {
    std::cout << "ParallelImgOS remote terminal client (Windows / Linux / macOS)\n"
              << "Interactive: imgclient --host <SERVER_IP> --port 9090 --user alice --pass alice123\n"
              << "Batch: imgclient --host <SERVER_IP> --user alice --pass alice123\n"
              << "       --submit sample_input.png --op gaussian_blur --priority normal\n"
              << "       --tile-size 64 --delay-ms 350 --wait --out result.png\n"
              << "Operations: grayscale invert gaussian_blur box_blur sharpen sobel_edge sepia brightness_contrast\n"
              << "Input and output paths with spaces must be quoted.\n\nCommands:\n"
              << "  login <user> <pass>\n"
              << "  submit <img_path> <op> <priority:normal|high> <tile_size> <delay_ms>\n"
              << "  jobs\n"
              << "  status <job_id>\n"
              << "  cancel <job_id>\n"
              << "  history <job_id> <tile_id>\n"
              << "  download <job_id> <out.png>\n"
              << "  overview                (admin)\n"
              << "  kill <pid>              (admin)\n"
              << "  fs_ls <path>            (admin)\n"
              << "  fs_stat\n"
              << "  quit\n";
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    WSADATA winsock{};
    if (::WSAStartup(MAKEWORD(2, 2), &winsock) != 0) {
        std::cerr << "Cannot initialize Windows sockets\n";
        return 1;
    }
    struct WinsockCleanup { ~WinsockCleanup() { ::WSACleanup(); } } winsock_cleanup;
#endif
    std::string host = "127.0.0.1";
    uint16_t port = 9090;
    std::string user, pass;
    std::string submit_file, op = "grayscale", priority = "normal", out_path;
    int tile_size = 64;
    int64_t delay_ms = 0;
    bool wait_done = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&](const char* f) -> std::string {
            if (i + 1 >= argc) { std::cerr << "Missing arg for " << f << "\n"; std::exit(1); }
            return argv[++i];
        };
        if (a == "--host") host = next("--host");
        else if (a == "--port") port = static_cast<uint16_t>(std::stoul(next("--port")));
        else if (a == "--user") user = next("--user");
        else if (a == "--pass") pass = next("--pass");
        else if (a == "--submit") submit_file = next("--submit");
        else if (a == "--op") op = next("--op");
        else if (a == "--priority") priority = next("--priority");
        else if (a == "--tile-size") tile_size = std::stoi(next("--tile-size"));
        else if (a == "--delay-ms") delay_ms = std::stoll(next("--delay-ms"));
        else if (a == "--wait") wait_done = true;
        else if (a == "--out") out_path = next("--out");
        else if (a == "--help" || a == "-h") { print_help(); return 0; }
        else { std::cerr << "Unknown option: " << a << "\n"; return 1; }
    }

    Socket fd = connect_tcp(host, port);
    if (fd == invalid_socket) {
        std::cerr << "Failed to connect to " << host << ":" << port << "\n";
        return 1;
    }

    std::string resp;
    if (!read_line(fd, resp)) {
        std::cerr << "Server closed connection\n";
        return 1;
    }
    std::cout << "[Server] " << resp << "\n";

    if (!user.empty()) {
        send_str(fd, "LOGIN " + user + " " + pass + "\n");
        if (!read_line(fd, resp) || resp.rfind("OK ", 0) != 0) {
            std::cerr << "Login failed: " << resp << "\n";
            return 1;
        }
        std::cout << "[Login] " << user << " authenticated\n";
    }

    // Batch mode if --submit given
    if (!submit_file.empty()) {
        std::vector<uint8_t> raw;
        if (!read_file_bytes(submit_file, raw)) {
            std::cerr << "Cannot read input file: " << submit_file << "\n";
            return 1;
        }
        size_t slash = submit_file.find_last_of("/\\");
        std::string fname = (slash == std::string::npos) ? submit_file : submit_file.substr(slash + 1);
        std::ostringstream cmd;
        cmd << "SUBMIT " << op << " " << priority << " " << tile_size << " " << delay_ms << " " << std::quoted(fname) << " " << raw.size() << "\n";
        send_str(fd, cmd.str());
        send_bytes(fd, raw.data(), raw.size());
        if (!read_line(fd, resp) || resp.rfind("OK ", 0) != 0) {
            std::cerr << "Submit failed: " << resp << "\n";
            return 1;
        }
        uint64_t jid = std::stoull(resp.substr(3));
        std::cout << "[Submitted] job_id=" << jid << "\n";

        if (wait_done) {
            while (true) {
                send_str(fd, "JOB_STATUS " + std::to_string(jid) + "\n");
                if (!read_line(fd, resp) || resp.rfind("OK ", 0) != 0) {
                    std::cerr << "Status failed: " << resp << "\n";
                    return 1;
                }
                auto j = common::JsonValue::parse(resp.substr(3));
                std::string st = j.get("status").as_string();
                std::cout << "  Job #" << jid << " status=" << st
                          << " tiles=" << j.get("completed_tiles").as_int()
                          << "/" << j.get("total_tiles").as_int()
                          << " retries=" << j.get("total_retries").as_int() << "\n";
                if (st == "COMPLETED") break;
                if (st == "FAILED" || st == "CANCELLED") return 1;
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
            if (!out_path.empty()) {
                send_str(fd, "DOWNLOAD " + std::to_string(jid) + "\n");
                if (!read_line(fd, resp) || resp.rfind("OK ", 0) != 0) {
                    std::cerr << "Download failed: " << resp << "\n";
                    return 1;
                }
                size_t len = std::stoull(resp.substr(3));
                std::vector<uint8_t> png;
                if (!read_exact(fd, png, len) || !write_file_bytes(out_path, png)) {
                    std::cerr << "Failed saving output PNG\n";
                    return 1;
                }
                std::cout << "[Downloaded] Saved " << len << " bytes to " << out_path << "\n";
            }
        }
        send_str(fd, "QUIT\n");
        close_socket(fd);
        return 0;
    }

    // Interactive REPL
    print_help();
    std::string line;
    while (std::cout << "imgclient> ", std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;
        if (cmd.empty()) continue;

        if (cmd == "help") { print_help(); continue; }
        if (cmd == "quit" || cmd == "exit") {
            send_str(fd, "QUIT\n");
            read_line(fd, resp);
            std::cout << resp << "\n";
            break;
        } else if (cmd == "login") {
            std::string u, p; iss >> u >> p;
            send_str(fd, "LOGIN " + u + " " + p + "\n");
            if (read_line(fd, resp)) std::cout << (resp.rfind("OK ", 0) == 0 ? "OK Authenticated" : resp) << "\n";
        } else if (cmd == "submit") {
            std::string path, sop, sprio = "normal";
            int ts = 64;
            int64_t dm = 200;
            iss >> std::quoted(path) >> sop >> sprio >> ts >> dm;
            std::vector<uint8_t> raw;
            if (!read_file_bytes(path, raw)) { std::cout << "ERR Cannot read file\n"; continue; }
            size_t slash = path.find_last_of("/\\");
            std::string fname = (slash == std::string::npos) ? path : path.substr(slash + 1);
            std::ostringstream hdr;
            hdr << "SUBMIT " << sop << " " << sprio << " " << ts << " " << dm << " " << std::quoted(fname) << " " << raw.size() << "\n";
            send_str(fd, hdr.str());
            send_bytes(fd, raw.data(), raw.size());
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "jobs") {
            send_str(fd, "LIST_JOBS\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "status") {
            uint64_t jid = 0; iss >> jid;
            send_str(fd, "JOB_STATUS " + std::to_string(jid) + "\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "cancel") {
            uint64_t jid = 0; iss >> jid;
            send_str(fd, "CANCEL_JOB " + std::to_string(jid) + "\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "history") {
            uint64_t jid = 0; uint32_t tid = 0; iss >> jid >> tid;
            send_str(fd, "TILE_HISTORY " + std::to_string(jid) + " " + std::to_string(tid) + "\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "download") {
            uint64_t jid = 0; std::string outp; iss >> jid >> std::quoted(outp);
            send_str(fd, "DOWNLOAD " + std::to_string(jid) + "\n");
            if (read_line(fd, resp) && resp.rfind("OK ", 0) == 0) {
                size_t len = std::stoull(resp.substr(3));
                std::vector<uint8_t> png;
                if (read_exact(fd, png, len) && write_file_bytes(outp, png)) {
                    std::cout << "Saved " << len << " bytes to " << outp << "\n";
                } else {
                    std::cout << "Download write error\n";
                }
            } else {
                std::cout << resp << "\n";
            }
        } else if (cmd == "overview") {
            send_str(fd, "ADMIN_OVERVIEW\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "kill") {
            int32_t pid = 0; iss >> pid;
            send_str(fd, "KILL_WORKER " + std::to_string(pid) + "\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "fs_ls") {
            std::string p = "/"; iss >> p;
            send_str(fd, "FS_LS " + p + "\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else if (cmd == "fs_stat") {
            send_str(fd, "FS_STAT\n");
            if (read_line(fd, resp)) std::cout << resp << "\n";
        } else {
            std::cout << "Unknown command. Type 'help'.\n";
        }
    }

    close_socket(fd);
    return 0;
}
