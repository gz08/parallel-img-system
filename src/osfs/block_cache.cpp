#include "osfs/block_cache.hpp"
#include <cstring>
#include <unistd.h>
#include <cerrno>

namespace osfs {

BlockCache::BlockCache(int fd, size_t capacity_blocks)
    : fd_(fd), capacity_(capacity_blocks) {}

BlockCache::~BlockCache() {
    if (fd_ >= 0) {
        flush_all();
    }
}

void BlockCache::set_fd(int fd) {
    fd_ = fd;
}

bool BlockCache::disk_read(uint32_t block_id, void* out_buf) {
    if (fd_ < 0) return false;
    off_t offset = static_cast<off_t>(block_id) * BLOCK_SIZE;
    size_t done = 0;
    auto* dst = static_cast<uint8_t*>(out_buf);
    while (done < BLOCK_SIZE) {
        ssize_t n = ::pread(fd_, dst + done, BLOCK_SIZE - done, offset + static_cast<off_t>(done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        done += static_cast<size_t>(n);
    }
    return true;
}

bool BlockCache::disk_write(uint32_t block_id, const void* in_buf) {
    if (fd_ < 0) return false;
    off_t offset = static_cast<off_t>(block_id) * BLOCK_SIZE;
    size_t done = 0;
    const auto* src = static_cast<const uint8_t*>(in_buf);
    while (done < BLOCK_SIZE) {
        ssize_t n = ::pwrite(fd_, src + done, BLOCK_SIZE - done, offset + static_cast<off_t>(done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

bool BlockCache::evict_one() {
    if (lru_.empty()) return true;
    auto it = std::prev(lru_.end());
    if (it->dirty) {
        if (!disk_write(it->block_id, it->data.data())) {
            return false;
        }
        ++writebacks_;
    }
    ++evictions_;
    map_.erase(it->block_id);
    lru_.erase(it);
    return true;
}

void BlockCache::resize(size_t new_capacity) {
    capacity_ = new_capacity;
    while (lru_.size() > capacity_) {
        evict_one();
    }
}

bool BlockCache::read_block(uint32_t block_id, void* out_buf) {
    if (trace_enabled_) {
        if (trace_.size() < 200000) trace_.push_back({block_id, false});
    }
    if (capacity_ == 0) {
        ++misses_;
        return disk_read(block_id, out_buf);
    }
    auto it = map_.find(block_id);
    if (it != map_.end()) {
        ++hits_;
        lru_.splice(lru_.begin(), lru_, it->second);
        std::memcpy(out_buf, it->second->data.data(), BLOCK_SIZE);
        return true;
    }

    ++misses_;
    Entry entry;
    entry.block_id = block_id;
    entry.dirty = false;
    if (!disk_read(block_id, entry.data.data())) {
        return false;
    }
    if (lru_.size() >= capacity_) {
        if (!evict_one()) return false;
    }
    lru_.push_front(std::move(entry));
    map_[block_id] = lru_.begin();
    std::memcpy(out_buf, lru_.front().data.data(), BLOCK_SIZE);
    return true;
}

bool BlockCache::write_block(uint32_t block_id, const void* in_buf) {
    if (trace_enabled_) {
        if (trace_.size() < 200000) trace_.push_back({block_id, true});
    }
    if (capacity_ == 0) {
        ++misses_;
        return disk_write(block_id, in_buf);
    }
    auto it = map_.find(block_id);
    if (it != map_.end()) {
        ++hits_;
        lru_.splice(lru_.begin(), lru_, it->second);
        std::memcpy(it->second->data.data(), in_buf, BLOCK_SIZE);
        it->second->dirty = true;
        return true;
    }

    ++misses_;
    if (lru_.size() >= capacity_) {
        if (!evict_one()) return false;
    }
    Entry entry;
    entry.block_id = block_id;
    entry.dirty = true;
    std::memcpy(entry.data.data(), in_buf, BLOCK_SIZE);
    lru_.push_front(std::move(entry));
    map_[block_id] = lru_.begin();
    return true;
}

bool BlockCache::flush_all() {
    if (fd_ < 0) return false;
    for (auto& e : lru_) {
        if (e.dirty) {
            if (!disk_write(e.block_id, e.data.data())) return false;
            e.dirty = false;
            ++writebacks_;
        }
    }
    ::fsync(fd_);
    return true;
}

void BlockCache::clear() {
    lru_.clear();
    map_.clear();
}

CacheStats BlockCache::stats() const {
    CacheStats s;
    s.capacity_blocks = capacity_;
    s.used_blocks = lru_.size();
    s.hits = hits_;
    s.misses = misses_;
    s.evictions = evictions_;
    s.writebacks = writebacks_;
    return s;
}

void BlockCache::reset_stats() {
    hits_ = 0;
    misses_ = 0;
    evictions_ = 0;
    writebacks_ = 0;
}

} // namespace osfs
