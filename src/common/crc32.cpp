#include "common/crc32.hpp"
#include <chrono>
#include <random>
#include <sstream>
#include <iomanip>

namespace common {

static uint32_t crc32_table[256];
static bool crc32_init_done = false;

static void init_crc32_table() {
    if (crc32_init_done) return;
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int j = 0; j < 8; ++j) {
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        crc32_table[i] = c;
    }
    crc32_init_done = true;
}

uint32_t crc32(const void* data, size_t len, uint32_t seed) {
    init_crc32_table();
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint32_t c = seed ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = crc32_table[(c ^ bytes[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t crc32(const std::vector<uint8_t>& buf) {
    return crc32(buf.data(), buf.size());
}

uint32_t crc32(const std::string& s) {
    return crc32(s.data(), s.size());
}

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

int64_t now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static const char B64_CHARS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode(const uint8_t* data, size_t len) {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t b = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) b |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) b |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(B64_CHARS[(b >> 18) & 0x3F]);
        out.push_back(B64_CHARS[(b >> 12) & 0x3F]);
        out.push_back((i + 1 < len) ? B64_CHARS[(b >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < len) ? B64_CHARS[b & 0x3F] : '=');
    }
    return out;
}

std::vector<uint8_t> base64_decode(const std::string& in) {
    int T[256];
    std::fill(std::begin(T), std::end(T), -1);
    for (int i = 0; i < 64; ++i) T[static_cast<uint8_t>(B64_CHARS[i])] = i;

    std::vector<uint8_t> out;
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        if (T[c] == -1) continue;
        val = (val << 6) + T[c];
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

std::string random_token(size_t hex_len) {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dis;
    std::ostringstream oss;
    while (oss.str().size() < hex_len) {
        oss << std::hex << std::setw(16) << std::setfill('0') << dis(gen);
    }
    return oss.str().substr(0, hex_len);
}

} // namespace common
