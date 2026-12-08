#pragma once
#include <cstdint>
#include <list>
#include <unordered_map>
#include <vector>
#include <array>
#include "osfs/disk_format.hpp"

namespace osfs {

struct CacheStats {
    size_t capacity_blocks = 0;
    size_t used_blocks = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
    uint64_t evictions = 0;
    uint64_t writebacks = 0;

    double hit_rate() const {
        uint64_t total = hits + misses;
        return total == 0 ? 0.0 : static_cast<double>(hits) / static_cast<double>(total);
    }
};

struct BlockAccessOp {
    uint32_t block_id;
    bool is_write;
};

class BlockCache {
public:
    BlockCache(int fd, size_t capacity_blocks);
    ~BlockCache();

    void set_fd(int fd);
    size_t capacity() const { return capacity_; }
    void resize(size_t new_capacity);

    bool read_block(uint32_t block_id, void* out_buf);
    bool write_block(uint32_t block_id, const void* in_buf);
    bool flush_all();
    void clear();

    CacheStats stats() const;
    void reset_stats();

    void set_trace_recording(bool enabled) { trace_enabled_ = enabled; }
    std::vector<BlockAccessOp> get_trace() const { return trace_; }
    void clear_trace() { trace_.clear(); }

private:
    struct Entry {
        uint32_t block_id = 0;
        bool dirty = false;
        std::array<uint8_t, BLOCK_SIZE> data{};
    };

    int fd_ = -1;
    size_t capacity_ = 128;
    std::list<Entry> lru_; // front = most recently used, back = least recently used
    std::unordered_map<uint32_t, std::list<Entry>::iterator> map_;

    uint64_t hits_ = 0;
    uint64_t misses_ = 0;
    uint64_t evictions_ = 0;
    uint64_t writebacks_ = 0;

    bool trace_enabled_ = false;
    std::vector<BlockAccessOp> trace_;

    bool disk_read(uint32_t block_id, void* out_buf);
    bool disk_write(uint32_t block_id, const void* in_buf);
    bool evict_one();
};

} // namespace osfs
