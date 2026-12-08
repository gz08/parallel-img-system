#include "server/http_server.hpp"
#include "server/benchmark.hpp"
#include "common/crc32.hpp"
#include "common/json.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <netinet/in.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>

namespace server {

namespace {

struct HttpRequest {
    std::string method;
    std::string path;
    std::string query;
    std::unordered_map<std::string, std::string> headers;
    std::string body;
};

static std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

static std::string url_decode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            try {
                int v = std::stoi(s.substr(i + 1, 2), nullptr, 16);
                out.push_back(static_cast<char>(v));
                i += 2;
                continue;
            } catch (...) {}
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

static std::unordered_map<std::string, std::string> parse_query(const std::string& q) {
    std::unordered_map<std::string, std::string> m;
    size_t pos = 0;
    while (pos < q.size()) {
        size_t amp = q.find('&', pos);
        if (amp == std::string::npos) amp = q.size();
        std::string pair = q.substr(pos, amp - pos);
        size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            m[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
        }
        pos = amp + 1;
    }
    return m;
}

static bool send_all(int fd, const void* buf, size_t len) {
    size_t sent = 0;
    const auto* p = static_cast<const uint8_t*>(buf);
    while (sent < len) {
        ssize_t n = ::send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

static void send_response(int fd, int code, const std::string& status, const std::string& content_type, const void* body, size_t len, const std::string& extra_headers = "") {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << code << " " << status << "\r\n"
        << "Content-Type: " << content_type << "\r\n"
        << "Content-Length: " << len << "\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Access-Control-Allow-Headers: Content-Type, X-Auth-Token\r\n"
        << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        << "Connection: close\r\n"
        << extra_headers
        << "\r\n";
    std::string hdr = oss.str();
    send_all(fd, hdr.data(), hdr.size());
    if (len > 0 && body) send_all(fd, body, len);
}

static void send_json(int fd, int code, const common::JsonValue& val) {
    std::string s = val.dump();
    send_response(fd, code, code == 200 ? "OK" : (code == 401 ? "Unauthorized" : (code == 403 ? "Forbidden" : (code == 404 ? "Not Found" : "Bad Request"))),
                  "application/json; charset=utf-8", s.data(), s.size());
}

static void send_error(int fd, int code, const std::string& msg) {
    common::JsonValue o = common::JsonValue::object();
    o["error"] = msg;
    send_json(fd, code, o);
}

static bool read_http_request(int fd, HttpRequest& req) {
    std::string raw;
    char buf[8192];
    size_t hdr_end = std::string::npos;

    while (hdr_end == std::string::npos) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        raw.append(buf, static_cast<size_t>(n));
        hdr_end = raw.find("\r\n\r\n");
        if (raw.size() > 64 * 1024 && hdr_end == std::string::npos) return false;
    }

    std::string hdr_part = raw.substr(0, hdr_end);
    std::string body_part = raw.substr(hdr_end + 4);

    std::istringstream iss(hdr_part);
    std::string req_line;
    if (!std::getline(iss, req_line)) return false;
    if (!req_line.empty() && req_line.back() == '\r') req_line.pop_back();

    std::istringstream rl(req_line);
    std::string full_target, ver;
    if (!(rl >> req.method >> full_target >> ver)) return false;

    size_t qpos = full_target.find('?');
    if (qpos == std::string::npos) {
        req.path = full_target;
    } else {
        req.path = full_target.substr(0, qpos);
        req.query = full_target.substr(qpos + 1);
    }

    std::string line;
    size_t content_len = 0;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t col = line.find(':');
        if (col != std::string::npos) {
            std::string k = to_lower(trim(line.substr(0, col)));
            std::string v = trim(line.substr(col + 1));
            req.headers[k] = v;
            if (k == "content-length") {
                try { content_len = std::stoull(v); } catch (...) { return false; }
            }
        }
    }

    if (content_len > 32u * 1024u * 1024u) return false;
    while (body_part.size() < content_len) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        body_part.append(buf, static_cast<size_t>(n));
    }
    if (body_part.size() > content_len) body_part.resize(content_len);
    req.body = std::move(body_part);
    return true;
}

static std::string mime_for_path(const std::string& p) {
    auto ends = [&](const std::string& ext) {
        return p.size() >= ext.size() && p.compare(p.size() - ext.size(), ext.size(), ext) == 0;
    };
    if (ends(".html")) return "text/html; charset=utf-8";
    if (ends(".js")) return "application/javascript; charset=utf-8";
    if (ends(".css")) return "text/css; charset=utf-8";
    if (ends(".png")) return "image/png";
    if (ends(".svg")) return "image/svg+xml";
    if (ends(".zip")) return "application/zip";
    return "application/octet-stream";
}

} // namespace

HttpServer::HttpServer(
    uint16_t port,
    const std::string& web_dir,
    const std::string& backup_dir,
    osfs::OSFileSystem& fs,
    AuthManager& auth,
    Scheduler& sched)
    : port_(port), web_dir_(web_dir), backup_dir_(backup_dir), fs_(fs), auth_(auth), sched_(sched) {}

HttpServer::~HttpServer() {
    stop();
}

bool HttpServer::start() {
    ::mkdir(backup_dir_.c_str(), 0755);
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
    accept_thread_ = std::thread(&HttpServer::accept_loop, this);
    return true;
}

void HttpServer::stop() {
    if (!running_.exchange(false)) return;
    if (listen_fd_ >= 0) {
        ::shutdown(listen_fd_, SHUT_RDWR);
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (accept_thread_.joinable()) accept_thread_.join();
}

void HttpServer::accept_loop() {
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

void HttpServer::handle_client(int client_fd) {
    HttpRequest req;
    if (!read_http_request(client_fd, req)) return;

    if (req.method == "OPTIONS") {
        send_response(client_fd, 200, "OK", "text/plain", "", 0);
        return;
    }

    auto qparams = parse_query(req.query);
    auto get_token = [&]() -> std::string {
        auto it = req.headers.find("x-auth-token");
        if (it != req.headers.end() && !it->second.empty()) return it->second;
        auto qit = qparams.find("token");
        if (qit != qparams.end()) return qit->second;
        return "";
    };

    // Static assets
    if (req.method == "GET" && (req.path == "/" || req.path == "/index.html" || req.path == "/app.js" || req.path == "/style.css" || req.path == "/downloads/teacher-client-windows.zip")) {
        std::string rel = (req.path == "/") ? "/index.html" : req.path;
        if (rel.find("..") != std::string::npos) {
            send_error(client_fd, 403, "Forbidden");
            return;
        }
        std::string full = web_dir_ + rel;
        std::ifstream ifs(full, std::ios::binary);
        if (!ifs) {
            send_error(client_fd, 404, "Web UI file not found: " + rel);
            return;
        }
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::string content = ss.str();
        send_response(client_fd, 200, "OK", mime_for_path(full), content.data(), content.size());
        return;
    }

    // Auth endpoints
    if (req.method == "POST" && req.path == "/api/login") {
        try {
            auto j = common::JsonValue::parse(req.body);
            SessionInfo sess;
            if (!auth_.login(j.get("username").as_string(), j.get("password").as_string(), sess)) {
                send_error(client_fd, 401, "Invalid username or password");
                return;
            }
            common::JsonValue res = common::JsonValue::object();
            res["token"] = sess.token;
            res["username"] = sess.username;
            res["role"] = sess.role;
            send_json(client_fd, 200, res);
        } catch (...) {
            send_error(client_fd, 400, "Invalid JSON");
        }
        return;
    }

    if (req.method == "POST" && req.path == "/api/register") {
        try {
            auto j = common::JsonValue::parse(req.body);
            std::string err;
            if (!auth_.register_user(j.get("username").as_string(), j.get("password").as_string(), &err)) {
                send_error(client_fd, 400, err);
                return;
            }
            common::JsonValue res = common::JsonValue::object();
            res["ok"] = true;
            send_json(client_fd, 200, res);
        } catch (...) {
            send_error(client_fd, 400, "Invalid JSON");
        }
        return;
    }

    // Authenticated endpoints
    SessionInfo sess;
    if (!auth_.validate(get_token(), sess)) {
        send_error(client_fd, 401, "Authentication required");
        return;
    }
    bool is_admin = (sess.role == "admin");

    if (req.method == "POST" && req.path == "/api/logout") {
        auth_.logout(sess.token);
        common::JsonValue res = common::JsonValue::object();
        res["ok"] = true;
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "GET" && req.path == "/api/me") {
        common::JsonValue res = common::JsonValue::object();
        res["username"] = sess.username;
        res["role"] = sess.role;
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "GET" && req.path == "/api/jobs") {
        common::JsonValue res = common::JsonValue::object();
        res["jobs"] = sched_.list_jobs_json(sess.username, is_admin);
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "POST" && req.path == "/api/jobs") {
        try {
            auto j = common::JsonValue::parse(req.body);
            std::string filename = j.get("filename").as_string_or("upload.png");
            img::ImageOp op = img::ImageOp::GRAYSCALE;
            if (!img::parse_op(j.get("op").as_string_or("grayscale"), op)) {
                send_error(client_fd, 400, "Unsupported image operation");
                return;
            }
            Priority prio = Priority::NORMAL;
            if (!parse_priority(j.get("priority").as_string_or("normal"), prio)) {
                send_error(client_fd, 400, "Invalid priority");
                return;
            }
            int tile_size = static_cast<int>(j.get("tile_size").as_int(64));
            int64_t delay_ms = j.contains("demo_delay_ms") ? j.get("demo_delay_ms").as_int(-1) : -1;
            std::vector<uint8_t> raw = common::base64_decode(j.get("image_base64").as_string());

            uint64_t jid = 0;
            std::string err;
            if (!sched_.submit_job(sess.username, filename, raw, op, prio, tile_size, delay_ms, jid, &err)) {
                send_error(client_fd, 400, err.empty() ? "Submit failed" : err);
                return;
            }
            common::JsonValue res = common::JsonValue::object();
            res["job_id"] = jid;
            res["status"] = "SUBMITTED";
            send_json(client_fd, 200, res);
        } catch (...) {
            send_error(client_fd, 400, "Invalid JSON payload");
        }
        return;
    }

    // Match /api/jobs/<id>...
    if (req.path.rfind("/api/jobs/", 0) == 0) {
        std::string rest = req.path.substr(10);
        std::vector<std::string> parts;
        std::istringstream pss(rest);
        std::string seg;
        while (std::getline(pss, seg, '/')) {
            if (!seg.empty()) parts.push_back(seg);
        }
        if (parts.empty()) { send_error(client_fd, 404, "Not found"); return; }

        uint64_t jid = 0;
        try { jid = std::stoull(parts[0]); } catch (...) { send_error(client_fd, 400, "Invalid job id"); return; }

        if (req.method == "GET" && parts.size() == 1) {
            bool found = false, forbidden = false;
            auto j = sched_.get_job_json(jid, sess.username, is_admin, &found, &forbidden);
            if (!found) { send_error(client_fd, 404, "Job not found"); return; }
            if (forbidden) { send_error(client_fd, 403, "Access denied"); return; }
            send_json(client_fd, 200, j);
            return;
        }
        if (req.method == "POST" && parts.size() == 2 && parts[1] == "cancel") {
            std::string error;
            int status = sched_.cancel_job(jid, sess.username, is_admin, &error);
            if (status != 200) { send_error(client_fd, status, error); return; }
            common::JsonValue result = common::JsonValue::object();
            result["job_id"] = jid;
            result["status"] = "CANCELLED";
            send_json(client_fd, 200, result);
            return;
        }
        if (req.method == "GET" && parts.size() == 2 && parts[1] == "input.png") {
            std::vector<uint8_t> png;
            bool forbidden = false;
            if (!sched_.get_job_input_png(jid, sess.username, is_admin, png, &forbidden)) {
                send_error(client_fd, forbidden ? 403 : 404, forbidden ? "Access denied" : "Input image not found");
                return;
            }
            send_response(client_fd, 200, "OK", "image/png", png.data(), png.size());
            return;
        }
        if (req.method == "GET" && parts.size() == 2 && parts[1] == "result.png") {
            std::vector<uint8_t> png;
            bool forbidden = false;
            if (!sched_.get_job_result_png(jid, sess.username, is_admin, png, &forbidden)) {
                send_error(client_fd, forbidden ? 403 : 404, forbidden ? "Access denied" : "Result not ready");
                return;
            }
            std::string extra;
            if (qparams.count("download") && qparams["download"] == "1") {
                extra = "Content-Disposition: attachment; filename=\"job_" + std::to_string(jid) + "_result.png\"\r\n";
            }
            send_response(client_fd, 200, "OK", "image/png", png.data(), png.size(), extra);
            return;
        }
        if (req.method == "GET" && parts.size() == 3 && parts[1] == "tiles") {
            std::string fname = parts[2];
            if (fname.size() > 4 && fname.compare(fname.size() - 4, 4, ".png") == 0) {
                uint32_t tid = 0;
                try { tid = static_cast<uint32_t>(std::stoul(fname.substr(0, fname.size() - 4))); }
                catch (...) { send_error(client_fd, 400, "Invalid tile id"); return; }
                std::vector<uint8_t> png;
                bool forbidden = false;
                if (!sched_.get_job_tile_png(jid, tid, sess.username, is_admin, png, &forbidden)) {
                    send_error(client_fd, forbidden ? 403 : 404, forbidden ? "Access denied" : "Tile not ready");
                    return;
                }
                send_response(client_fd, 200, "OK", "image/png", png.data(), png.size());
                return;
            }
        }
        if (req.method == "GET" && parts.size() == 4 && parts[1] == "tiles" && parts[3] == "history") {
            uint32_t tid = 0;
            try { tid = static_cast<uint32_t>(std::stoul(parts[2])); } catch (...) { send_error(client_fd, 400, "Invalid tile id"); return; }
            bool found = false, forbidden = false;
            auto h = sched_.get_tile_history_json(jid, tid, sess.username, is_admin, &found, &forbidden);
            if (!found) { send_error(client_fd, 404, "Tile not found"); return; }
            if (forbidden) { send_error(client_fd, 403, "Access denied"); return; }
            send_json(client_fd, 200, h);
            return;
        }
    }

    if (req.method == "GET" && req.path == "/api/fs/info") {
        auto fi = fs_.info();
        common::JsonValue o = common::JsonValue::object();
        o["mounted"] = fi.mounted;
        o["disk_path"] = fi.disk_path;
        o["block_size"] = fi.block_size;
        o["total_blocks"] = fi.total_blocks;
        o["free_blocks"] = fi.free_blocks;
        o["data_blocks"] = fi.data_blocks;
        o["total_inodes"] = fi.total_inodes;
        o["free_inodes"] = fi.free_inodes;
        o["data_start"] = fi.data_start;
        common::JsonValue co = common::JsonValue::object();
        co["capacity_blocks"] = static_cast<uint64_t>(fi.cache.capacity_blocks);
        co["used_blocks"] = static_cast<uint64_t>(fi.cache.used_blocks);
        co["hits"] = fi.cache.hits;
        co["misses"] = fi.cache.misses;
        co["evictions"] = fi.cache.evictions;
        co["writebacks"] = fi.cache.writebacks;
        co["hit_rate"] = fi.cache.hit_rate();
        o["cache"] = std::move(co);
        send_json(client_fd, 200, o);
        return;
    }

    // Admin endpoints
    if (!is_admin) {
        send_error(client_fd, 403, "Admin role required");
        return;
    }

    if (req.method == "GET" && req.path == "/api/admin/overview") {
        auto ov = sched_.get_admin_overview_json();
        auto fi = fs_.info();
        common::JsonValue fso = common::JsonValue::object();
        fso["total_blocks"] = fi.total_blocks;
        fso["free_blocks"] = fi.free_blocks;
        fso["total_inodes"] = fi.total_inodes;
        fso["free_inodes"] = fi.free_inodes;
        fso["cache_capacity"] = static_cast<uint64_t>(fi.cache.capacity_blocks);
        fso["cache_used"] = static_cast<uint64_t>(fi.cache.used_blocks);
        fso["cache_hits"] = fi.cache.hits;
        fso["cache_misses"] = fi.cache.misses;
        fso["cache_hit_rate"] = fi.cache.hit_rate();
        ov["fs"] = std::move(fso);
        send_json(client_fd, 200, ov);
        return;
    }

    if (req.method == "POST" && req.path.rfind("/api/admin/workers/", 0) == 0) {
        std::string rest = req.path.substr(19);
        size_t sl = rest.find('/');
        if (sl != std::string::npos && rest.substr(sl) == "/kill") {
            int32_t pid = 0;
            try { pid = std::stoi(rest.substr(0, sl)); } catch (...) { send_error(client_fd, 400, "Invalid PID"); return; }
            std::string err;
            if (!sched_.kill_worker(pid, &err)) {
                send_error(client_fd, 404, err);
                return;
            }
            common::JsonValue res = common::JsonValue::object();
            res["ok"] = true;
            res["killed_pid"] = pid;
            send_json(client_fd, 200, res);
            return;
        }
    }

    if (req.method == "POST" && req.path == "/api/admin/policy") {
        try {
            auto j = common::JsonValue::parse(req.body);
            SchedPolicy p;
            if (!parse_policy(j.get("policy").as_string(), p)) {
                send_error(client_fd, 400, "Unknown policy");
                return;
            }
            sched_.set_policy(p);
            common::JsonValue res = common::JsonValue::object();
            res["policy"] = policy_to_string(p);
            send_json(client_fd, 200, res);
        } catch (...) {
            send_error(client_fd, 400, "Invalid JSON");
        }
        return;
    }

    if (req.method == "POST" && req.path == "/api/admin/demo_delay") {
        try {
            auto j = common::JsonValue::parse(req.body);
            int64_t d = j.get("demo_delay_ms").as_int(0);
            sched_.set_demo_delay_ms(d);
            common::JsonValue res = common::JsonValue::object();
            res["demo_delay_ms"] = sched_.get_demo_delay_ms();
            send_json(client_fd, 200, res);
        } catch (...) {
            send_error(client_fd, 400, "Invalid JSON");
        }
        return;
    }

    if (req.method == "GET" && req.path == "/api/fs/ls") {
        std::string fpath = qparams.count("path") ? qparams["path"] : "/";
        std::vector<osfs::DirEntryInfo> list;
        std::string err;
        if (!fs_.list_dir(fpath, list, &err)) {
            send_error(client_fd, 404, err);
            return;
        }
        common::JsonValue res = common::JsonValue::object();
        res["path"] = fpath;
        common::JsonValue arr = common::JsonValue::array();
        for (const auto& e : list) {
            common::JsonValue eo = common::JsonValue::object();
            eo["name"] = e.name;
            eo["inode_id"] = e.inode_id;
            eo["type"] = (e.type == osfs::INODE_DIR ? "dir" : "file");
            eo["size"] = e.size;
            eo["blocks_used"] = e.blocks_used;
            arr.push_back(std::move(eo));
        }
        res["entries"] = std::move(arr);
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "GET" && req.path == "/api/fs/cat") {
        std::string fpath = qparams.count("path") ? qparams["path"] : "";
        std::vector<uint8_t> data;
        std::string err;
        if (!fs_.read_file(fpath, data, &err)) {
            send_error(client_fd, 404, err);
            return;
        }
        bool is_text = true;
        size_t preview_len = std::min<size_t>(data.size(), 8192);
        for (size_t i = 0; i < preview_len; ++i) {
            uint8_t c = data[i];
            if (c < 0x09 || (c > 0x0D && c < 0x20)) { is_text = false; break; }
        }
        common::JsonValue res = common::JsonValue::object();
        res["path"] = fpath;
        res["size"] = static_cast<uint64_t>(data.size());
        res["is_text"] = is_text;
        if (is_text) {
            res["content"] = std::string(reinterpret_cast<const char*>(data.data()), preview_len);
        } else {
            res["content"] = "(binary file, " + std::to_string(data.size()) + " bytes, CRC32=" +
                             std::to_string(common::crc32(data)) + ")";
        }
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "POST" && req.path == "/api/admin/cache/capacity") {
        try {
            auto j = common::JsonValue::parse(req.body);
            size_t cap = static_cast<size_t>(std::max<int64_t>(0, j.get("capacity").as_int(256)));
            fs_.set_cache_capacity(cap);
            common::JsonValue res = common::JsonValue::object();
            res["capacity"] = static_cast<uint64_t>(cap);
            send_json(client_fd, 200, res);
        } catch (...) {
            send_error(client_fd, 400, "Invalid JSON");
        }
        return;
    }

    if (req.method == "POST" && req.path == "/api/admin/cache/benchmark") {
        auto trace = fs_.get_recorded_trace();
        if (trace.size() < 200) {
            // Generate a realistic Zipf/working-set OSFS trace (metadata hot blocks + tile sweeps)
            trace.clear();
            auto fi = fs_.info();
            uint32_t max_blk = std::max<uint32_t>(32, std::min<uint32_t>(fi.total_blocks, 512));
            uint32_t state = 0x12345678u;
            for (int i = 0; i < 4000; ++i) {
                state = state * 1664525u + 1013904223u;
                uint32_t r = state % 100;
                uint32_t blk;
                if (r < 55) blk = 1 + (state >> 8) % 16;          // hot metadata / superblock / dir blocks
                else if (r < 85) blk = 17 + (state >> 12) % 64;   // warm working set
                else blk = 81 + (state >> 16) % (max_blk - 81);   // cold streaming blocks
                trace.push_back({blk, (state % 5) == 0});
            }
        }
        std::vector<size_t> caps = {4, 8, 16, 32, 64, 128, 256, 512};
        auto pts = fs_.benchmark_cache_capacities(trace, caps);
        common::JsonValue res = common::JsonValue::object();
        res["trace_length"] = static_cast<uint64_t>(trace.size());
        common::JsonValue arr = common::JsonValue::array();
        for (const auto& pt : pts) {
            common::JsonValue p = common::JsonValue::object();
            p["capacity_blocks"] = static_cast<uint64_t>(pt.capacity_blocks);
            p["hits"] = pt.hits;
            p["misses"] = pt.misses;
            p["evictions"] = pt.evictions;
            p["writebacks"] = pt.writebacks;
            p["hit_rate"] = pt.hit_rate;
            arr.push_back(std::move(p));
        }
        res["points"] = std::move(arr);
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "POST" && req.path == "/api/admin/fs/backup") {
        std::string name = "backup_" + std::to_string(common::now_ms()) + ".osbk";
        std::string full = backup_dir_ + "/" + name;
        osfs::BackupHeader hdr{};
        std::string err;
        if (!fs_.backup_to(full, &hdr, &err)) {
            send_error(client_fd, 500, err);
            return;
        }
        common::JsonValue res = common::JsonValue::object();
        res["name"] = name;
        res["disk_bytes"] = hdr.disk_bytes;
        res["crc32"] = hdr.crc32;
        res["created_ms"] = hdr.created_ms;
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "GET" && req.path == "/api/admin/fs/backups") {
        common::JsonValue res = common::JsonValue::object();
        common::JsonValue arr = common::JsonValue::array();
        DIR* d = ::opendir(backup_dir_.c_str());
        if (d) {
            struct dirent* ent;
            while ((ent = ::readdir(d)) != nullptr) {
                std::string n = ent->d_name;
                if (n.size() > 5 && n.compare(n.size() - 5, 5, ".osbk") == 0) {
                    struct stat st{};
                    std::string p = backup_dir_ + "/" + n;
                    if (::stat(p.c_str(), &st) == 0) {
                        common::JsonValue o = common::JsonValue::object();
                        o["name"] = n;
                        o["size_bytes"] = static_cast<int64_t>(st.st_size);
                        o["mtime_ms"] = static_cast<int64_t>(st.st_mtime) * static_cast<int64_t>(1000);
                        arr.push_back(std::move(o));
                    }
                }
            }
            ::closedir(d);
        }
        res["backups"] = std::move(arr);
        send_json(client_fd, 200, res);
        return;
    }

    if (req.method == "POST" && req.path == "/api/admin/fs/restore") {
        try {
            auto j = common::JsonValue::parse(req.body);
            std::string name = j.get("name").as_string();
            if (name.empty() || name.find('/') != std::string::npos || name.find("..") != std::string::npos) {
                send_error(client_fd, 400, "Invalid backup name");
                return;
            }
            std::string err;
            bool busy = false;
            if (!sched_.restore_backup(backup_dir_ + "/" + name, &err, &busy)) {
                send_error(client_fd, busy ? 409 : 500, err);
                return;
            }
            auth_.init_default_users();
            common::JsonValue res = common::JsonValue::object();
            res["restored"] = name;
            send_json(client_fd, 200, res);
        } catch (...) {
            send_error(client_fd, 400, "Invalid JSON");
        }
        return;
    }

    if (req.method == "POST" && req.path == "/api/admin/scheduler/benchmark") {
        std::unique_lock<std::mutex> lock(benchmark_mutex_, std::try_to_lock);
        if (!lock.owns_lock()) { send_error(client_fd, 409, "An experiment is already running"); return; }
        std::string pattern = backup_dir_ + "/experiment_XXXXXX";
        if (!::mkdtemp(pattern.data())) { send_error(client_fd, 500, "Cannot create experiment directory"); return; }
        common::JsonValue result;
        std::string error;
        if (!run_actual_benchmark(pattern, result, error)) { send_error(client_fd, 500, error); return; }
        send_json(client_fd, 200, result);
        return;
    }

    send_error(client_fd, 404, "Endpoint not found");
}

} // namespace server
