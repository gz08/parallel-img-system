#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "osfs/disk_format.hpp"
#include "osfs/block_cache.hpp"

namespace osfs {

struct FileStat {
    uint32_t inode_id = 0;
    uint16_t type = INODE_FREE;
    uint16_t links = 0;
    uint64_t size = 0;
    uint32_t blocks_used = 0;
    int64_t  ctime_ms = 0;
    int64_t  mtime_ms = 0;
};

struct DirEntryInfo {
    std::string name;
    uint32_t inode_id = 0;
    uint16_t type = INODE_FREE;
    uint64_t size = 0;
    uint32_t blocks_used = 0;
};

struct FsInfo {
    bool mounted = false;
    std::string disk_path;
    uint32_t block_size = BLOCK_SIZE;
    uint32_t total_blocks = 0;
    uint32_t free_blocks = 0;
    uint32_t data_blocks = 0;
    uint32_t total_inodes = 0;
    uint32_t free_inodes = 0;
    uint32_t inode_table_start = 0;
    uint32_t data_bitmap_start = 0;
    uint32_t data_start = 0;
    CacheStats cache;
};

struct CacheBenchPoint {
    size_t capacity_blocks = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
    uint64_t evictions = 0;
    uint64_t writebacks = 0;
    double hit_rate = 0.0;
};

class OSFileSystem {
public:
    OSFileSystem() = default;
    ~OSFileSystem();

    OSFileSystem(const OSFileSystem&) = delete;
    OSFileSystem& operator=(const OSFileSystem&) = delete;

    bool format(const std::string& disk_path, uint32_t total_mb = 64, uint32_t total_inodes = 4096, std::string* err = nullptr);
    bool mount(const std::string& disk_path, size_t cache_capacity_blocks = 256, std::string* err = nullptr);
    bool unmount();
    bool is_mounted() const;

    bool mkdir(const std::string& path, std::string* err = nullptr);
    bool mkdir_p(const std::string& path, std::string* err = nullptr);
    bool rmdir(const std::string& path, std::string* err = nullptr);
    bool list_dir(const std::string& path, std::vector<DirEntryInfo>& out, std::string* err = nullptr);
    bool exists(const std::string& path);

    // Atomic write prevents half-written files on ENOSPC or crash.
    bool write_file_atomic(const std::string& path, const void* data, size_t len, std::string* err = nullptr);
    bool write_file_atomic(const std::string& path, const std::vector<uint8_t>& data, std::string* err = nullptr) {
        return write_file_atomic(path, data.data(), data.size(), err);
    }
    bool write_file_atomic(const std::string& path, const std::string& text, std::string* err = nullptr) {
        return write_file_atomic(path, text.data(), text.size(), err);
    }

    bool read_file(const std::string& path, std::vector<uint8_t>& out, std::string* err = nullptr);
    bool read_file_text(const std::string& path, std::string& out, std::string* err = nullptr);
    bool unlink(const std::string& path, std::string* err = nullptr);
    bool stat(const std::string& path, FileStat& out, std::string* err = nullptr);

    FsInfo info();
    void set_cache_capacity(size_t capacity_blocks);
    void reset_cache_stats();
    bool flush();

    // Backup & restore extension
    bool backup_to(const std::string& backup_path, BackupHeader* out_header = nullptr, std::string* err = nullptr);
    bool restore_from(const std::string& backup_path, std::string* err = nullptr);

    // LRU block cache benchmark extension
    void set_trace_recording(bool enabled);
    std::vector<BlockAccessOp> get_recorded_trace();
    std::vector<CacheBenchPoint> benchmark_cache_capacities(
        const std::vector<BlockAccessOp>& trace,
        const std::vector<size_t>& capacities);

private:
    mutable std::recursive_mutex mtx_;
    int fd_ = -1;
    std::string disk_path_;
    size_t cache_capacity_ = 256;
    Superblock sb_{};
    std::unique_ptr<BlockCache> cache_;

    static uint32_t compute_sb_checksum(const Superblock& sb);
    bool flush_superblock();

    bool read_inode(uint32_t inode_id, DiskInode& out);
    bool write_inode(uint32_t inode_id, const DiskInode& in);

    int32_t alloc_inode(uint16_t type);
    void free_inode(uint32_t inode_id);

    int32_t alloc_data_block();
    void free_data_block(uint32_t abs_block_id);

    bool get_file_block(const DiskInode& inode, uint32_t file_block_idx, uint32_t& out_abs_block, bool allocate, std::string* err);
    bool free_inode_blocks(DiskInode& inode);

    bool resolve_path(const std::string& path, uint32_t& out_inode_id, std::string* err = nullptr);
    bool split_parent(const std::string& path, uint32_t& out_parent_inode, std::string& out_name, std::string* err = nullptr);
    bool dir_lookup(uint32_t dir_inode_id, const std::string& name, uint32_t& out_inode_id, uint16_t* out_type = nullptr);
    bool dir_add_or_replace(uint32_t dir_inode_id, const std::string& name, uint32_t child_inode, uint16_t child_type, uint32_t* out_replaced_inode, std::string* err);
    bool dir_remove(uint32_t dir_inode_id, const std::string& name, uint32_t* out_removed_inode = nullptr);
    bool dir_is_empty(uint32_t dir_inode_id);

    bool write_inode_data(DiskInode& inode, const uint8_t* data, size_t len, std::string* err);
};

} // namespace osfs
