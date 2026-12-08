#include "server/auth.hpp"
#include "common/crc32.hpp"
#include "common/json.hpp"
#include <iomanip>
#include <sstream>

namespace server {

AuthManager::AuthManager(osfs::OSFileSystem& fs) : fs_(fs) {}

std::string AuthManager::hash_password(const std::string& username, const std::string& password) {
    // Salted iterative hash using CRC32 + FNV-1a mixing (self-contained C++17)
    std::string input = "osfs_salt_2026:" + username + ":" + password;
    uint64_t h1 = 14695981039346656037ULL;
    uint32_t h2 = common::crc32(input);
    for (int round = 0; round < 1000; ++round) {
        for (unsigned char c : input) {
            h1 ^= c;
            h1 *= 1099511628211ULL;
        }
        h2 = common::crc32(&h1, sizeof(h1), h2);
    }
    std::ostringstream oss;
    oss << std::hex << std::setw(16) << std::setfill('0') << h1
        << std::setw(8) << std::setfill('0') << h2;
    return oss.str();
}

bool AuthManager::init_default_users() {
    std::lock_guard<std::mutex> lk(mtx_);
    fs_.mkdir_p("/etc");
    if (load_users_from_fs() && !users_.empty()) {
        return true;
    }
    users_.clear();
    auto add = [&](const std::string& u, const std::string& p, const std::string& role) {
        users_[u] = UserAccount{u, hash_password(u, p), role};
    };
    add("alice", "alice123", "user");
    add("bob", "bob123", "user");
    add("admin", "admin123", "admin");
    return save_users_to_fs();
}

bool AuthManager::load_users_from_fs() {
    std::string text;
    if (!fs_.read_file_text("/etc/users.json", text)) return false;
    try {
        auto root = common::JsonValue::parse(text);
        if (!root.is_array()) return false;
        users_.clear();
        for (const auto& item : root.as_array()) {
            UserAccount ua;
            ua.username = item.get("username").as_string();
            ua.password_hash = item.get("password_hash").as_string();
            ua.role = item.get("role").as_string_or("user");
            if (!ua.username.empty()) users_[ua.username] = std::move(ua);
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool AuthManager::save_users_to_fs() {
    common::JsonValue arr = common::JsonValue::array();
    for (const auto& kv : users_) {
        common::JsonValue obj = common::JsonValue::object();
        obj["username"] = kv.second.username;
        obj["password_hash"] = kv.second.password_hash;
        obj["role"] = kv.second.role;
        arr.push_back(std::move(obj));
    }
    return fs_.write_file_atomic("/etc/users.json", arr.dump(2));
}

bool AuthManager::login(const std::string& username, const std::string& password, SessionInfo& out_session) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = users_.find(username);
    if (it == users_.end()) return false;
    if (it->second.password_hash != hash_password(username, password)) return false;

    SessionInfo s;
    s.token = common::random_token(32);
    s.username = it->second.username;
    s.role = it->second.role;
    s.created_ms = common::now_ms();
    sessions_[s.token] = s;
    common::JsonValue saved = common::JsonValue::object();
    saved["username"] = s.username;
    saved["created_ms"] = s.created_ms;
    fs_.mkdir_p("/sessions");
    if (!fs_.write_file_atomic("/sessions/" + s.token, saved.dump()) || !fs_.flush()) {
        sessions_.erase(s.token);
        return false;
    }
    out_session = s;
    return true;
}

bool AuthManager::register_user(const std::string& username, const std::string& password, std::string* err) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (username.size() < 2 || username.size() > 32 || password.size() < 4) {
        if (err) *err = "Username must be 2..32 chars and password >= 4 chars";
        return false;
    }
    if (users_.count(username)) {
        if (err) *err = "User already exists";
        return false;
    }
    users_[username] = UserAccount{username, hash_password(username, password), "user"};
    if (!save_users_to_fs()) {
        if (err) *err = "Failed saving user database to OSFS";
        return false;
    }
    return true;
}

bool AuthManager::validate(const std::string& token, SessionInfo& out_session) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = sessions_.find(token);
    if (it == sessions_.end()) {
        if (token.size() != 32 || token.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos) return false;
        std::string data;
        if (!fs_.read_file_text("/sessions/" + token, data)) return false;
        try {
            auto saved = common::JsonValue::parse(data);
            auto user = users_.find(saved.get("username").as_string());
            if (user == users_.end()) return false;
            SessionInfo restored;
            restored.token = token;
            restored.username = user->second.username;
            restored.role = user->second.role;
            restored.created_ms = saved.get("created_ms").as_int();
            it = sessions_.emplace(token, restored).first;
        } catch (...) { return false; }
    }
    out_session = it->second;
    return true;
}

void AuthManager::logout(const std::string& token) {
    std::lock_guard<std::mutex> lk(mtx_);
    sessions_.erase(token);
    fs_.unlink("/sessions/" + token);
    fs_.flush();
}

} // namespace server
