#pragma once
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "osfs/fs.hpp"

namespace server {

struct UserAccount {
    std::string username;
    std::string password_hash;
    std::string role; // "user" or "admin"
};

struct SessionInfo {
    std::string token;
    std::string username;
    std::string role;
    int64_t created_ms = 0;
};

class AuthManager {
public:
    explicit AuthManager(osfs::OSFileSystem& fs);

    bool init_default_users();
    bool login(const std::string& username, const std::string& password, SessionInfo& out_session);
    bool register_user(const std::string& username, const std::string& password, std::string* err = nullptr);
    bool validate(const std::string& token, SessionInfo& out_session);
    void logout(const std::string& token);

    static std::string hash_password(const std::string& username, const std::string& password);

private:
    osfs::OSFileSystem& fs_;
    std::mutex mtx_;
    std::unordered_map<std::string, UserAccount> users_;
    std::unordered_map<std::string, SessionInfo> sessions_;

    bool load_users_from_fs();
    bool save_users_to_fs();
};

} // namespace server
