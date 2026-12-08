#include "ipc/protocol.hpp"
#include "common/crc32.hpp"
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

namespace ipc {

static bool write_all(int fd, const void* buf, size_t len) {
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

static bool read_all(int fd, void* buf, size_t len) {
    size_t got = 0;
    auto* p = static_cast<uint8_t*>(buf);
    while (got < len) {
        ssize_t n = ::recv(fd, p + got, len - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

bool send_msg(int fd, MsgType type, const void* payload, uint32_t len) {
    MsgHeader hdr{};
    hdr.magic = IPC_MAGIC;
    hdr.type = static_cast<uint32_t>(type);
    hdr.payload_len = len;
    hdr.payload_crc32 = (len > 0 && payload) ? common::crc32(payload, len) : 0;

    if (!write_all(fd, &hdr, sizeof(hdr))) return false;
    if (len > 0 && payload) {
        if (!write_all(fd, payload, len)) return false;
    }
    return true;
}

bool recv_msg(int fd, MsgType& out_type, std::vector<uint8_t>& out_payload) {
    MsgHeader hdr{};
    if (!read_all(fd, &hdr, sizeof(hdr))) return false;
    if (hdr.magic != IPC_MAGIC || hdr.payload_len > 128u * 1024u * 1024u) return false;

    out_type = static_cast<MsgType>(hdr.type);
    out_payload.resize(hdr.payload_len);
    if (hdr.payload_len > 0) {
        if (!read_all(fd, out_payload.data(), hdr.payload_len)) return false;
        if (common::crc32(out_payload.data(), hdr.payload_len) != hdr.payload_crc32) {
            return false;
        }
    }
    return true;
}

} // namespace ipc
