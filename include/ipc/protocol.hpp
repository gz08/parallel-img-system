#pragma once
#include <cstdint>
#include <vector>

namespace ipc {

constexpr uint32_t IPC_MAGIC = 0x49504331; // "IPC1"

enum class MsgType : uint32_t {
    ASSIGN_TILE = 1,
    TILE_RESULT = 2,
    SHUTDOWN    = 3,
};

#pragma pack(push, 1)
struct MsgHeader {
    uint32_t magic;
    uint32_t type;
    uint32_t payload_len;
    uint32_t payload_crc32;
};

struct TileAssignHeader {
    uint64_t job_id;
    uint32_t tile_id;
    uint32_t attempt_id;
    uint32_t op;
    uint32_t demo_delay_ms;
    int32_t  full_w;
    int32_t  full_h;
    int32_t  tile_x;
    int32_t  tile_y;
    int32_t  tile_w;
    int32_t  tile_h;
    int32_t  rx0;
    int32_t  ry0;
    int32_t  rw;
    int32_t  rh;
    // Followed by rw * rh * 3 RGB bytes
};

struct TileResultHeader {
    uint64_t job_id;
    uint32_t tile_id;
    uint32_t attempt_id;
    int32_t  worker_pid;
    uint32_t status; // 0 = OK
    int64_t  elapsed_ms;
    int32_t  tile_w;
    int32_t  tile_h;
    // Followed by tile_w * tile_h * 3 RGB bytes
};
#pragma pack(pop)

bool send_msg(int fd, MsgType type, const void* payload, uint32_t len);
bool recv_msg(int fd, MsgType& out_type, std::vector<uint8_t>& out_payload);

} // namespace ipc
