#pragma once
#include <cstdint>

namespace osfs {

constexpr uint32_t BLOCK_SIZE = 4096;
constexpr uint32_t OSFS_MAGIC = 0x4F534653; // "OSFS"
constexpr uint32_t OSFS_VERSION = 1;
constexpr uint32_t OSFS_BACKUP_MAGIC = 0x4F53424B; // "OSBK"
constexpr uint32_t MAX_DIRECT_BLOCKS = 12;
constexpr uint32_t PTRS_PER_BLOCK = BLOCK_SIZE / sizeof(uint32_t); // 1024
constexpr uint32_t MAX_NAME_LEN = 55;

enum InodeType : uint16_t {
    INODE_FREE = 0,
    INODE_FILE = 1,
    INODE_DIR  = 2,
};

#pragma pack(push, 1)
struct Superblock {
    uint32_t magic;
    uint32_t version;
    uint32_t block_size;
    uint32_t total_blocks;
    uint32_t total_inodes;

    uint32_t inode_bitmap_start;
    uint32_t inode_bitmap_blocks;

    uint32_t data_bitmap_start;
    uint32_t data_bitmap_blocks;

    uint32_t inode_table_start;
    uint32_t inode_table_blocks;

    uint32_t data_start;
    uint32_t data_blocks;

    uint32_t free_inodes;
    uint32_t free_blocks;
    uint32_t root_inode;

    uint32_t clean_unmount;
    uint32_t checksum;
    uint8_t  reserved[BLOCK_SIZE - 18 * sizeof(uint32_t)];
};

struct DiskInode {
    uint32_t id;
    uint16_t type;       // InodeType
    uint16_t links;
    uint64_t size;
    int64_t  ctime_ms;
    int64_t  mtime_ms;
    uint32_t direct[MAX_DIRECT_BLOCKS];
    uint32_t indirect1;
    uint32_t indirect2;
    uint32_t blocks_used;
    uint32_t reserved[9];
};

struct DirEntry {
    uint32_t inode_id;
    uint16_t type;       // InodeType
    uint16_t name_len;
    char     name[56];   // null-terminated
};

struct BackupHeader {
    uint32_t magic;
    uint32_t version;
    uint64_t disk_bytes;
    uint32_t crc32;
    int64_t  created_ms;
    uint8_t  reserved[36];
};
#pragma pack(pop)

static_assert(sizeof(Superblock) == BLOCK_SIZE, "Superblock must be 4096 bytes");
static_assert(sizeof(DiskInode) == 128, "DiskInode must be 128 bytes");
static_assert(sizeof(DirEntry) == 64, "DirEntry must be 64 bytes");
static_assert(sizeof(BackupHeader) == 64, "BackupHeader must be 64 bytes");

constexpr uint32_t INODES_PER_BLOCK = BLOCK_SIZE / sizeof(DiskInode); // 32
constexpr uint32_t DIR_ENTRIES_PER_BLOCK = BLOCK_SIZE / sizeof(DirEntry); // 64

} // namespace osfs
