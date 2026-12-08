#include "osfs/fs.hpp"
#include "common/crc32.hpp"
#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>

namespace osfs {

static bool pread_exact(int fd, void* buf, size_t len, off_t offset) {
    size_t done = 0;
    auto* dst = static_cast<uint8_t*>(buf);
    while (done < len) {
        ssize_t n = ::pread(fd, dst + done, len - done, offset + static_cast<off_t>(done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        done += static_cast<size_t>(n);
    }
    return true;
}

static bool pwrite_exact(int fd, const void* buf, size_t len, off_t offset) {
    size_t done = 0;
    const auto* src = static_cast<const uint8_t*>(buf);
    while (done < len) {
        ssize_t n = ::pwrite(fd, src + done, len - done, offset + static_cast<off_t>(done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

OSFileSystem::~OSFileSystem() {
    unmount();
}

uint32_t OSFileSystem::compute_sb_checksum(const Superblock& sb) {
    Superblock copy = sb;
    copy.checksum = 0;
    return common::crc32(&copy, sizeof(Superblock));
}

bool OSFileSystem::flush_superblock() {
    sb_.checksum = compute_sb_checksum(sb_);
    return pwrite_exact(fd_, &sb_, sizeof(Superblock), 0);
}

bool OSFileSystem::format(const std::string& disk_path, uint32_t total_mb, uint32_t total_inodes, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ >= 0) unmount();

    uint64_t total_bytes = static_cast<uint64_t>(total_mb) * 1024ULL * 1024ULL;
    uint32_t total_blocks = static_cast<uint32_t>(total_bytes / BLOCK_SIZE);
    if (total_blocks < 64) {
        if (err) *err = "Disk too small (minimum 64 blocks)";
        return false;
    }
    if (total_inodes < 64) total_inodes = 64;
    // Align inodes to INODES_PER_BLOCK
    total_inodes = ((total_inodes + INODES_PER_BLOCK - 1) / INODES_PER_BLOCK) * INODES_PER_BLOCK;

    uint32_t bits_per_block = BLOCK_SIZE * 8;
    uint32_t inode_bitmap_blocks = (total_inodes + bits_per_block - 1) / bits_per_block;
    uint32_t inode_table_blocks = total_inodes / INODES_PER_BLOCK;

    // Estimate data bitmap blocks conservatively
    uint32_t meta_base = 1 + inode_bitmap_blocks + inode_table_blocks;
    uint32_t rem = (total_blocks > meta_base) ? (total_blocks - meta_base) : 0;
    uint32_t data_bitmap_blocks = (rem + bits_per_block - 1) / bits_per_block;
    if (data_bitmap_blocks == 0) data_bitmap_blocks = 1;

    uint32_t data_start = 1 + inode_bitmap_blocks + data_bitmap_blocks + inode_table_blocks;
    if (data_start + 8 >= total_blocks) {
        if (err) *err = "Disk size too small for inode metadata";
        return false;
    }
    uint32_t data_blocks = total_blocks - data_start;

    int fd = ::open(disk_path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        if (err) *err = std::string("Failed to create disk image: ") + std::strerror(errno);
        return false;
    }

    // Zero-fill or ftruncate
    if (::ftruncate(fd, static_cast<off_t>(total_blocks) * BLOCK_SIZE) != 0) {
        if (err) *err = std::string("ftruncate failed: ") + std::strerror(errno);
        ::close(fd);
        return false;
    }

    std::vector<uint8_t> zero_blk(BLOCK_SIZE, 0);
    for (uint32_t b = 0; b < data_start; ++b) {
        if (!pwrite_exact(fd, zero_blk.data(), BLOCK_SIZE, static_cast<off_t>(b) * BLOCK_SIZE)) {
            if (err) *err = "Failed to zero metadata blocks";
            ::close(fd);
            return false;
        }
    }

    Superblock sb{};
    sb.magic = OSFS_MAGIC;
    sb.version = OSFS_VERSION;
    sb.block_size = BLOCK_SIZE;
    sb.total_blocks = total_blocks;
    sb.total_inodes = total_inodes;
    sb.inode_bitmap_start = 1;
    sb.inode_bitmap_blocks = inode_bitmap_blocks;
    sb.data_bitmap_start = 1 + inode_bitmap_blocks;
    sb.data_bitmap_blocks = data_bitmap_blocks;
    sb.inode_table_start = sb.data_bitmap_start + data_bitmap_blocks;
    sb.inode_table_blocks = inode_table_blocks;
    sb.data_start = data_start;
    sb.data_blocks = data_blocks;
    sb.free_inodes = total_inodes - 2; // inode 0 reserved, inode 1 is '/'
    sb.free_blocks = data_blocks - 1;  // 1 block for root dir
    sb.root_inode = 1;
    sb.clean_unmount = 1;
    sb.checksum = compute_sb_checksum(sb);

    if (!pwrite_exact(fd, &sb, sizeof(Superblock), 0)) {
        if (err) *err = "Failed to write superblock";
        ::close(fd);
        return false;
    }

    // Mark inode 0 (reserved) and inode 1 (root) in inode bitmap
    std::vector<uint8_t> ibmp(BLOCK_SIZE, 0);
    ibmp[0] = 0x03; // bits 0 and 1
    if (!pwrite_exact(fd, ibmp.data(), BLOCK_SIZE, static_cast<off_t>(sb.inode_bitmap_start) * BLOCK_SIZE)) {
        ::close(fd);
        return false;
    }

    // Mark data block 0 (abs block = data_start) in data bitmap
    std::vector<uint8_t> dbmp(BLOCK_SIZE, 0);
    dbmp[0] = 0x01;
    if (!pwrite_exact(fd, dbmp.data(), BLOCK_SIZE, static_cast<off_t>(sb.data_bitmap_start) * BLOCK_SIZE)) {
        ::close(fd);
        return false;
    }

    // Write root inode (inode 1)
    int64_t now = common::now_ms();
    std::vector<uint8_t> itab_blk(BLOCK_SIZE, 0);
    DiskInode root{};
    root.id = 1;
    root.type = INODE_DIR;
    root.links = 2;
    root.size = 2 * sizeof(DirEntry);
    root.ctime_ms = now;
    root.mtime_ms = now;
    root.direct[0] = data_start;
    root.blocks_used = 1;
    std::memcpy(itab_blk.data() + sizeof(DiskInode), &root, sizeof(DiskInode));
    if (!pwrite_exact(fd, itab_blk.data(), BLOCK_SIZE, static_cast<off_t>(sb.inode_table_start) * BLOCK_SIZE)) {
        ::close(fd);
        return false;
    }

    // Write root directory entries '.' and '..'
    std::vector<uint8_t> rdir_blk(BLOCK_SIZE, 0);
    DirEntry entries[2]{};
    entries[0].inode_id = 1;
    entries[0].type = INODE_DIR;
    entries[0].name_len = 1;
    std::strcpy(entries[0].name, ".");
    entries[1].inode_id = 1;
    entries[1].type = INODE_DIR;
    entries[1].name_len = 2;
    std::strcpy(entries[1].name, "..");
    std::memcpy(rdir_blk.data(), entries, sizeof(entries));
    if (!pwrite_exact(fd, rdir_blk.data(), BLOCK_SIZE, static_cast<off_t>(data_start) * BLOCK_SIZE)) {
        ::close(fd);
        return false;
    }

    ::fsync(fd);
    ::close(fd);
    return true;
}

bool OSFileSystem::mount(const std::string& disk_path, size_t cache_capacity_blocks, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ >= 0) unmount();

    int fd = ::open(disk_path.c_str(), O_RDWR);
    if (fd < 0) {
        if (err) *err = std::string("Failed to open disk image: ") + std::strerror(errno);
        return false;
    }

    Superblock sb{};
    if (!pread_exact(fd, &sb, sizeof(Superblock), 0)) {
        if (err) *err = "Failed to read superblock";
        ::close(fd);
        return false;
    }
    if (sb.magic != OSFS_MAGIC || sb.block_size != BLOCK_SIZE) {
        if (err) *err = "Invalid OSFS superblock magic or block size";
        ::close(fd);
        return false;
    }
    if (compute_sb_checksum(sb) != sb.checksum) {
        if (err) *err = "Superblock checksum mismatch";
        ::close(fd);
        return false;
    }

    fd_ = fd;
    disk_path_ = disk_path;
    cache_capacity_ = cache_capacity_blocks;
    sb_ = sb;
    sb_.clean_unmount = 0;
    flush_superblock();
    cache_ = std::make_unique<BlockCache>(fd_, cache_capacity_);
    return true;
}

bool OSFileSystem::unmount() {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) return true;
    if (cache_) {
        cache_->flush_all();
        cache_.reset();
    }
    sb_.clean_unmount = 1;
    flush_superblock();
    ::fsync(fd_);
    ::close(fd_);
    fd_ = -1;
    return true;
}

bool OSFileSystem::is_mounted() const {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    return fd_ >= 0;
}

bool OSFileSystem::read_inode(uint32_t inode_id, DiskInode& out) {
    if (inode_id == 0 || inode_id >= sb_.total_inodes) return false;
    uint32_t blk_offset = inode_id / INODES_PER_BLOCK;
    uint32_t idx_in_blk = inode_id % INODES_PER_BLOCK;
    uint8_t buf[BLOCK_SIZE];
    if (!cache_->read_block(sb_.inode_table_start + blk_offset, buf)) return false;
    std::memcpy(&out, buf + idx_in_blk * sizeof(DiskInode), sizeof(DiskInode));
    return true;
}

bool OSFileSystem::write_inode(uint32_t inode_id, const DiskInode& in) {
    if (inode_id == 0 || inode_id >= sb_.total_inodes) return false;
    uint32_t blk_offset = inode_id / INODES_PER_BLOCK;
    uint32_t idx_in_blk = inode_id % INODES_PER_BLOCK;
    uint8_t buf[BLOCK_SIZE];
    if (!cache_->read_block(sb_.inode_table_start + blk_offset, buf)) return false;
    std::memcpy(buf + idx_in_blk * sizeof(DiskInode), &in, sizeof(DiskInode));
    return cache_->write_block(sb_.inode_table_start + blk_offset, buf);
}

int32_t OSFileSystem::alloc_inode(uint16_t type) {
    if (sb_.free_inodes == 0) return -1;
    uint8_t buf[BLOCK_SIZE];
    for (uint32_t b = 0; b < sb_.inode_bitmap_blocks; ++b) {
        if (!cache_->read_block(sb_.inode_bitmap_start + b, buf)) return -1;
        for (uint32_t byte_i = 0; byte_i < BLOCK_SIZE; ++byte_i) {
            if (buf[byte_i] == 0xFF) continue;
            for (int bit = 0; bit < 8; ++bit) {
                uint32_t ino = b * BLOCK_SIZE * 8 + byte_i * 8 + static_cast<uint32_t>(bit);
                if (ino == 0) continue;
                if (ino >= sb_.total_inodes) return -1;
                if ((buf[byte_i] & (1u << bit)) == 0) {
                    buf[byte_i] |= static_cast<uint8_t>(1u << bit);
                    if (!cache_->write_block(sb_.inode_bitmap_start + b, buf)) return -1;
                    --sb_.free_inodes;
                    DiskInode di{};
                    di.id = ino;
                    di.type = type;
                    di.links = 1;
                    di.ctime_ms = di.mtime_ms = common::now_ms();
                    write_inode(ino, di);
                    return static_cast<int32_t>(ino);
                }
            }
        }
    }
    return -1;
}

void OSFileSystem::free_inode(uint32_t inode_id) {
    if (inode_id <= 1 || inode_id >= sb_.total_inodes) return;
    uint32_t b = inode_id / (BLOCK_SIZE * 8);
    uint32_t rem = inode_id % (BLOCK_SIZE * 8);
    uint32_t byte_i = rem / 8;
    int bit = static_cast<int>(rem % 8);

    uint8_t buf[BLOCK_SIZE];
    if (cache_->read_block(sb_.inode_bitmap_start + b, buf)) {
        if (buf[byte_i] & (1u << bit)) {
            buf[byte_i] &= static_cast<uint8_t>(~(1u << bit));
            cache_->write_block(sb_.inode_bitmap_start + b, buf);
            ++sb_.free_inodes;
        }
    }
    DiskInode empty{};
    write_inode(inode_id, empty);
}

int32_t OSFileSystem::alloc_data_block() {
    if (sb_.free_blocks == 0) return -1;
    uint8_t buf[BLOCK_SIZE];
    for (uint32_t b = 0; b < sb_.data_bitmap_blocks; ++b) {
        if (!cache_->read_block(sb_.data_bitmap_start + b, buf)) return -1;
        for (uint32_t byte_i = 0; byte_i < BLOCK_SIZE; ++byte_i) {
            if (buf[byte_i] == 0xFF) continue;
            for (int bit = 0; bit < 8; ++bit) {
                uint32_t rel = b * BLOCK_SIZE * 8 + byte_i * 8 + static_cast<uint32_t>(bit);
                if (rel >= sb_.data_blocks) return -1;
                if ((buf[byte_i] & (1u << bit)) == 0) {
                    buf[byte_i] |= static_cast<uint8_t>(1u << bit);
                    if (!cache_->write_block(sb_.data_bitmap_start + b, buf)) return -1;
                    --sb_.free_blocks;
                    uint32_t abs_blk = sb_.data_start + rel;
                    uint8_t zeros[BLOCK_SIZE] = {0};
                    cache_->write_block(abs_blk, zeros);
                    return static_cast<int32_t>(abs_blk);
                }
            }
        }
    }
    return -1;
}

void OSFileSystem::free_data_block(uint32_t abs_block_id) {
    if (abs_block_id < sb_.data_start || abs_block_id >= sb_.total_blocks) return;
    uint32_t rel = abs_block_id - sb_.data_start;
    uint32_t b = rel / (BLOCK_SIZE * 8);
    uint32_t rem = rel % (BLOCK_SIZE * 8);
    uint32_t byte_i = rem / 8;
    int bit = static_cast<int>(rem % 8);
    uint8_t buf[BLOCK_SIZE];
    if (cache_->read_block(sb_.data_bitmap_start + b, buf)) {
        if (buf[byte_i] & (1u << bit)) {
            buf[byte_i] &= static_cast<uint8_t>(~(1u << bit));
            cache_->write_block(sb_.data_bitmap_start + b, buf);
            ++sb_.free_blocks;
        }
    }
}

bool OSFileSystem::get_file_block(const DiskInode& inode, uint32_t file_block_idx, uint32_t& out_abs_block, bool allocate, std::string* err) {
    // Note: allocate is handled through mutable wrapper in write path; const version is read-only.
    (void)allocate;
    if (file_block_idx < MAX_DIRECT_BLOCKS) {
        out_abs_block = inode.direct[file_block_idx];
        return out_abs_block != 0;
    }
    uint32_t idx = file_block_idx - MAX_DIRECT_BLOCKS;
    if (idx < PTRS_PER_BLOCK) {
        if (inode.indirect1 == 0) return false;
        uint32_t ptrs[PTRS_PER_BLOCK];
        if (!cache_->read_block(inode.indirect1, ptrs)) {
            if (err) *err = "Failed reading indirect1 block";
            return false;
        }
        out_abs_block = ptrs[idx];
        return out_abs_block != 0;
    }
    idx -= PTRS_PER_BLOCK;
    if (idx < PTRS_PER_BLOCK * PTRS_PER_BLOCK) {
        if (inode.indirect2 == 0) return false;
        uint32_t l1[PTRS_PER_BLOCK];
        if (!cache_->read_block(inode.indirect2, l1)) return false;
        uint32_t i1 = idx / PTRS_PER_BLOCK;
        uint32_t i2 = idx % PTRS_PER_BLOCK;
        if (l1[i1] == 0) return false;
        uint32_t l2[PTRS_PER_BLOCK];
        if (!cache_->read_block(l1[i1], l2)) return false;
        out_abs_block = l2[i2];
        return out_abs_block != 0;
    }
    if (err) *err = "File block index out of range";
    return false;
}

bool OSFileSystem::free_inode_blocks(DiskInode& inode) {
    for (uint32_t i = 0; i < MAX_DIRECT_BLOCKS; ++i) {
        if (inode.direct[i] != 0) {
            free_data_block(inode.direct[i]);
            inode.direct[i] = 0;
        }
    }
    if (inode.indirect1 != 0) {
        uint32_t ptrs[PTRS_PER_BLOCK];
        if (cache_->read_block(inode.indirect1, ptrs)) {
            for (uint32_t i = 0; i < PTRS_PER_BLOCK; ++i) {
                if (ptrs[i] != 0) free_data_block(ptrs[i]);
            }
        }
        free_data_block(inode.indirect1);
        inode.indirect1 = 0;
    }
    if (inode.indirect2 != 0) {
        uint32_t l1[PTRS_PER_BLOCK];
        if (cache_->read_block(inode.indirect2, l1)) {
            for (uint32_t i = 0; i < PTRS_PER_BLOCK; ++i) {
                if (l1[i] != 0) {
                    uint32_t l2[PTRS_PER_BLOCK];
                    if (cache_->read_block(l1[i], l2)) {
                        for (uint32_t j = 0; j < PTRS_PER_BLOCK; ++j) {
                            if (l2[j] != 0) free_data_block(l2[j]);
                        }
                    }
                    free_data_block(l1[i]);
                }
            }
        }
        free_data_block(inode.indirect2);
        inode.indirect2 = 0;
    }
    inode.size = 0;
    inode.blocks_used = 0;
    return true;
}

bool OSFileSystem::write_inode_data(DiskInode& inode, const uint8_t* data, size_t len, std::string* err) {
    free_inode_blocks(inode);
    uint32_t num_blocks = static_cast<uint32_t>((len + BLOCK_SIZE - 1) / BLOCK_SIZE);

    auto alloc_at = [&](uint32_t fblk, uint32_t& out_abs) -> bool {
        if (fblk < MAX_DIRECT_BLOCKS) {
            int32_t b = alloc_data_block();
            if (b < 0) return false;
            inode.direct[fblk] = static_cast<uint32_t>(b);
            ++inode.blocks_used;
            out_abs = static_cast<uint32_t>(b);
            return true;
        }
        uint32_t idx = fblk - MAX_DIRECT_BLOCKS;
        if (idx < PTRS_PER_BLOCK) {
            if (inode.indirect1 == 0) {
                int32_t ib = alloc_data_block();
                if (ib < 0) return false;
                inode.indirect1 = static_cast<uint32_t>(ib);
                ++inode.blocks_used;
            }
            uint32_t ptrs[PTRS_PER_BLOCK];
            if (!cache_->read_block(inode.indirect1, ptrs)) return false;
            int32_t b = alloc_data_block();
            if (b < 0) return false;
            ptrs[idx] = static_cast<uint32_t>(b);
            if (!cache_->write_block(inode.indirect1, ptrs)) return false;
            ++inode.blocks_used;
            out_abs = static_cast<uint32_t>(b);
            return true;
        }
        idx -= PTRS_PER_BLOCK;
        if (idx < PTRS_PER_BLOCK * PTRS_PER_BLOCK) {
            if (inode.indirect2 == 0) {
                int32_t ib2 = alloc_data_block();
                if (ib2 < 0) return false;
                inode.indirect2 = static_cast<uint32_t>(ib2);
                ++inode.blocks_used;
            }
            uint32_t l1[PTRS_PER_BLOCK];
            if (!cache_->read_block(inode.indirect2, l1)) return false;
            uint32_t i1 = idx / PTRS_PER_BLOCK;
            uint32_t i2 = idx % PTRS_PER_BLOCK;
            if (l1[i1] == 0) {
                int32_t lib = alloc_data_block();
                if (lib < 0) return false;
                l1[i1] = static_cast<uint32_t>(lib);
                if (!cache_->write_block(inode.indirect2, l1)) return false;
                ++inode.blocks_used;
            }
            uint32_t l2[PTRS_PER_BLOCK];
            if (!cache_->read_block(l1[i1], l2)) return false;
            int32_t b = alloc_data_block();
            if (b < 0) return false;
            l2[i2] = static_cast<uint32_t>(b);
            if (!cache_->write_block(l1[i1], l2)) return false;
            ++inode.blocks_used;
            out_abs = static_cast<uint32_t>(b);
            return true;
        }
        return false;
    };

    for (uint32_t i = 0; i < num_blocks; ++i) {
        uint32_t abs_blk = 0;
        if (!alloc_at(i, abs_blk)) {
            free_inode_blocks(inode);
            if (err) *err = "No space left on OSFS disk (ENOSPC)";
            return false;
        }
        uint8_t blk_buf[BLOCK_SIZE] = {0};
        size_t offset = static_cast<size_t>(i) * BLOCK_SIZE;
        size_t chunk = std::min<size_t>(BLOCK_SIZE, len - offset);
        std::memcpy(blk_buf, data + offset, chunk);
        if (!cache_->write_block(abs_blk, blk_buf)) {
            free_inode_blocks(inode);
            if (err) *err = "I/O write error";
            return false;
        }
    }
    inode.size = len;
    inode.mtime_ms = common::now_ms();
    return true;
}

static std::vector<std::string> split_components(const std::string& path) {
    std::vector<std::string> parts;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && path[i] == '/') ++i;
        if (i >= path.size()) break;
        size_t j = i;
        while (j < path.size() && path[j] != '/') ++j;
        std::string part = path.substr(i, j - i);
        if (part == ".") {
            // no-op
        } else if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else {
            parts.push_back(std::move(part));
        }
        i = j;
    }
    return parts;
}

bool OSFileSystem::dir_lookup(uint32_t dir_inode_id, const std::string& name, uint32_t& out_inode_id, uint16_t* out_type) {
    DiskInode dir{};
    if (!read_inode(dir_inode_id, dir) || dir.type != INODE_DIR) return false;
    uint32_t num_entries = static_cast<uint32_t>(dir.size / sizeof(DirEntry));
    uint32_t total_blocks = (num_entries + DIR_ENTRIES_PER_BLOCK - 1) / DIR_ENTRIES_PER_BLOCK;

    for (uint32_t b = 0; b < total_blocks; ++b) {
        uint32_t abs_blk = 0;
        if (!get_file_block(dir, b, abs_blk, false, nullptr)) continue;
        DirEntry entries[DIR_ENTRIES_PER_BLOCK];
        if (!cache_->read_block(abs_blk, entries)) return false;
        for (uint32_t k = 0; k < DIR_ENTRIES_PER_BLOCK; ++k) {
            uint32_t idx = b * DIR_ENTRIES_PER_BLOCK + k;
            if (idx >= num_entries) break;
            if (entries[k].inode_id != 0 && entries[k].name_len == name.size() &&
                std::strncmp(entries[k].name, name.c_str(), MAX_NAME_LEN) == 0) {
                out_inode_id = entries[k].inode_id;
                if (out_type) *out_type = entries[k].type;
                return true;
            }
        }
    }
    return false;
}

bool OSFileSystem::dir_add_or_replace(uint32_t dir_inode_id, const std::string& name, uint32_t child_inode, uint16_t child_type, uint32_t* out_replaced_inode, std::string* err) {
    if (name.empty() || name.size() > MAX_NAME_LEN) {
        if (err) *err = "Filename length invalid (1..55 chars)";
        return false;
    }
    DiskInode dir{};
    if (!read_inode(dir_inode_id, dir) || dir.type != INODE_DIR) {
        if (err) *err = "Parent is not a directory";
        return false;
    }
    if (out_replaced_inode) *out_replaced_inode = 0;

    uint32_t num_entries = static_cast<uint32_t>(dir.size / sizeof(DirEntry));
    uint32_t total_blocks = (num_entries + DIR_ENTRIES_PER_BLOCK - 1) / DIR_ENTRIES_PER_BLOCK;

    int64_t free_blk = -1;
    int64_t free_slot = -1;

    for (uint32_t b = 0; b < total_blocks; ++b) {
        uint32_t abs_blk = 0;
        if (!get_file_block(dir, b, abs_blk, false, nullptr)) continue;
        DirEntry entries[DIR_ENTRIES_PER_BLOCK];
        if (!cache_->read_block(abs_blk, entries)) return false;
        for (uint32_t k = 0; k < DIR_ENTRIES_PER_BLOCK; ++k) {
            uint32_t idx = b * DIR_ENTRIES_PER_BLOCK + k;
            if (idx >= num_entries) break;
            if (entries[k].inode_id != 0 && entries[k].name_len == name.size() &&
                std::strncmp(entries[k].name, name.c_str(), MAX_NAME_LEN) == 0) {
                if (out_replaced_inode) *out_replaced_inode = entries[k].inode_id;
                entries[k].inode_id = child_inode;
                entries[k].type = child_type;
                dir.mtime_ms = common::now_ms();
                cache_->write_block(abs_blk, entries);
                write_inode(dir_inode_id, dir);
                return true;
            }
            if (entries[k].inode_id == 0 && free_blk < 0) {
                free_blk = static_cast<int64_t>(abs_blk);
                free_slot = static_cast<int64_t>(k);
            }
        }
    }

    // Reuse free slot if found
    if (free_blk >= 0) {
        DirEntry entries[DIR_ENTRIES_PER_BLOCK];
        if (!cache_->read_block(static_cast<uint32_t>(free_blk), entries)) return false;
        DirEntry& e = entries[free_slot];
        std::memset(&e, 0, sizeof(DirEntry));
        e.inode_id = child_inode;
        e.type = child_type;
        e.name_len = static_cast<uint16_t>(name.size());
        std::memcpy(e.name, name.data(), name.size());
        dir.mtime_ms = common::now_ms();
        cache_->write_block(static_cast<uint32_t>(free_blk), entries);
        write_inode(dir_inode_id, dir);
        return true;
    }

    // Append at end
    uint32_t slot_in_blk = num_entries % DIR_ENTRIES_PER_BLOCK;
    uint32_t blk_idx = num_entries / DIR_ENTRIES_PER_BLOCK;
    uint32_t abs_blk = 0;
    if (slot_in_blk == 0) {
        if (blk_idx >= MAX_DIRECT_BLOCKS) {
            // Also support indirect1 for huge directories
            uint32_t idx1 = blk_idx - MAX_DIRECT_BLOCKS;
            if (idx1 >= PTRS_PER_BLOCK) {
                if (err) *err = "Directory full";
                return false;
            }
            if (dir.indirect1 == 0) {
                int32_t ib = alloc_data_block();
                if (ib < 0) { if (err) *err = "ENOSPC"; return false; }
                dir.indirect1 = static_cast<uint32_t>(ib);
                ++dir.blocks_used;
            }
            uint32_t ptrs[PTRS_PER_BLOCK];
            cache_->read_block(dir.indirect1, ptrs);
            int32_t nb = alloc_data_block();
            if (nb < 0) { if (err) *err = "ENOSPC"; return false; }
            ptrs[idx1] = static_cast<uint32_t>(nb);
            cache_->write_block(dir.indirect1, ptrs);
            ++dir.blocks_used;
            abs_blk = static_cast<uint32_t>(nb);
        } else {
            int32_t nb = alloc_data_block();
            if (nb < 0) { if (err) *err = "ENOSPC"; return false; }
            dir.direct[blk_idx] = static_cast<uint32_t>(nb);
            ++dir.blocks_used;
            abs_blk = static_cast<uint32_t>(nb);
        }
    } else {
        if (!get_file_block(dir, blk_idx, abs_blk, false, err)) return false;
    }

    DirEntry entries[DIR_ENTRIES_PER_BLOCK];
    if (!cache_->read_block(abs_blk, entries)) return false;
    DirEntry& e = entries[slot_in_blk];
    std::memset(&e, 0, sizeof(DirEntry));
    e.inode_id = child_inode;
    e.type = child_type;
    e.name_len = static_cast<uint16_t>(name.size());
    std::memcpy(e.name, name.data(), name.size());
    cache_->write_block(abs_blk, entries);

    dir.size += sizeof(DirEntry);
    dir.mtime_ms = common::now_ms();
    write_inode(dir_inode_id, dir);
    return true;
}

bool OSFileSystem::dir_remove(uint32_t dir_inode_id, const std::string& name, uint32_t* out_removed_inode) {
    DiskInode dir{};
    if (!read_inode(dir_inode_id, dir) || dir.type != INODE_DIR) return false;
    uint32_t num_entries = static_cast<uint32_t>(dir.size / sizeof(DirEntry));
    uint32_t total_blocks = (num_entries + DIR_ENTRIES_PER_BLOCK - 1) / DIR_ENTRIES_PER_BLOCK;

    for (uint32_t b = 0; b < total_blocks; ++b) {
        uint32_t abs_blk = 0;
        if (!get_file_block(dir, b, abs_blk, false, nullptr)) continue;
        DirEntry entries[DIR_ENTRIES_PER_BLOCK];
        if (!cache_->read_block(abs_blk, entries)) return false;
        for (uint32_t k = 0; k < DIR_ENTRIES_PER_BLOCK; ++k) {
            uint32_t idx = b * DIR_ENTRIES_PER_BLOCK + k;
            if (idx >= num_entries) break;
            if (entries[k].inode_id != 0 && entries[k].name_len == name.size() &&
                std::strncmp(entries[k].name, name.c_str(), MAX_NAME_LEN) == 0) {
                if (out_removed_inode) *out_removed_inode = entries[k].inode_id;
                std::memset(&entries[k], 0, sizeof(DirEntry));
                cache_->write_block(abs_blk, entries);
                dir.mtime_ms = common::now_ms();
                write_inode(dir_inode_id, dir);
                return true;
            }
        }
    }
    return false;
}

bool OSFileSystem::dir_is_empty(uint32_t dir_inode_id) {
    DiskInode dir{};
    if (!read_inode(dir_inode_id, dir) || dir.type != INODE_DIR) return false;
    uint32_t num_entries = static_cast<uint32_t>(dir.size / sizeof(DirEntry));
    uint32_t total_blocks = (num_entries + DIR_ENTRIES_PER_BLOCK - 1) / DIR_ENTRIES_PER_BLOCK;
    for (uint32_t b = 0; b < total_blocks; ++b) {
        uint32_t abs_blk = 0;
        if (!get_file_block(dir, b, abs_blk, false, nullptr)) continue;
        DirEntry entries[DIR_ENTRIES_PER_BLOCK];
        if (!cache_->read_block(abs_blk, entries)) return false;
        for (uint32_t k = 0; k < DIR_ENTRIES_PER_BLOCK; ++k) {
            uint32_t idx = b * DIR_ENTRIES_PER_BLOCK + k;
            if (idx >= num_entries) break;
            if (entries[k].inode_id != 0) {
                std::string n(entries[k].name, entries[k].name_len);
                if (n != "." && n != "..") return false;
            }
        }
    }
    return true;
}

bool OSFileSystem::resolve_path(const std::string& path, uint32_t& out_inode_id, std::string* err) {
    if (path.empty() || path[0] != '/') {
        if (err) *err = "Path must be absolute";
        return false;
    }
    auto parts = split_components(path);
    uint32_t cur = sb_.root_inode;
    for (const auto& p : parts) {
        uint32_t next = 0;
        if (!dir_lookup(cur, p, next, nullptr)) {
            if (err) *err = "Path not found: " + path;
            return false;
        }
        cur = next;
    }
    out_inode_id = cur;
    return true;
}

bool OSFileSystem::split_parent(const std::string& path, uint32_t& out_parent_inode, std::string& out_name, std::string* err) {
    if (path.empty() || path[0] != '/') {
        if (err) *err = "Path must be absolute";
        return false;
    }
    auto parts = split_components(path);
    if (parts.empty()) {
        if (err) *err = "Cannot operate on root '/' directly";
        return false;
    }
    out_name = parts.back();
    parts.pop_back();
    uint32_t cur = sb_.root_inode;
    for (const auto& p : parts) {
        uint32_t next = 0;
        uint16_t t = 0;
        if (!dir_lookup(cur, p, next, &t) || t != INODE_DIR) {
            if (err) *err = "Parent directory does not exist";
            return false;
        }
        cur = next;
    }
    out_parent_inode = cur;
    return true;
}

bool OSFileSystem::mkdir(const std::string& path, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }

    uint32_t parent_ino = 0;
    std::string name;
    if (!split_parent(path, parent_ino, name, err)) return false;

    uint32_t existing = 0;
    if (dir_lookup(parent_ino, name, existing, nullptr)) {
        if (err) *err = "Already exists";
        return false;
    }

    int32_t new_ino = alloc_inode(INODE_DIR);
    if (new_ino < 0) {
        if (err) *err = "No free inodes";
        return false;
    }
    int32_t blk = alloc_data_block();
    if (blk < 0) {
        free_inode(static_cast<uint32_t>(new_ino));
        flush_superblock();
        if (err) *err = "No free data blocks (ENOSPC)";
        return false;
    }

    DiskInode di{};
    read_inode(static_cast<uint32_t>(new_ino), di);
    di.type = INODE_DIR;
    di.links = 2;
    di.size = 2 * sizeof(DirEntry);
    di.direct[0] = static_cast<uint32_t>(blk);
    di.blocks_used = 1;

    DirEntry entries[DIR_ENTRIES_PER_BLOCK]{};
    entries[0].inode_id = static_cast<uint32_t>(new_ino);
    entries[0].type = INODE_DIR;
    entries[0].name_len = 1;
    std::strcpy(entries[0].name, ".");
    entries[1].inode_id = parent_ino;
    entries[1].type = INODE_DIR;
    entries[1].name_len = 2;
    std::strcpy(entries[1].name, "..");
    cache_->write_block(static_cast<uint32_t>(blk), entries);
    write_inode(static_cast<uint32_t>(new_ino), di);

    if (!dir_add_or_replace(parent_ino, name, static_cast<uint32_t>(new_ino), INODE_DIR, nullptr, err)) {
        free_data_block(static_cast<uint32_t>(blk));
        free_inode(static_cast<uint32_t>(new_ino));
        flush_superblock();
        return false;
    }
    flush_superblock();
    return true;
}

bool OSFileSystem::mkdir_p(const std::string& path, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }
    auto parts = split_components(path);
    std::string cur_path;
    for (const auto& p : parts) {
        cur_path += "/" + p;
        uint32_t ino = 0;
        if (!resolve_path(cur_path, ino, nullptr)) {
            if (!mkdir(cur_path, err)) return false;
        } else {
            DiskInode di{};
            if (!read_inode(ino, di) || di.type != INODE_DIR) {
                if (err) *err = cur_path + " exists and is not a directory";
                return false;
            }
        }
    }
    return true;
}

bool OSFileSystem::rmdir(const std::string& path, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }

    uint32_t parent_ino = 0;
    std::string name;
    if (!split_parent(path, parent_ino, name, err)) return false;
    if (name == "." || name == "..") {
        if (err) *err = "Invalid directory name";
        return false;
    }

    uint32_t target = 0;
    uint16_t type = 0;
    if (!dir_lookup(parent_ino, name, target, &type)) {
        if (err) *err = "Directory not found";
        return false;
    }
    if (type != INODE_DIR) {
        if (err) *err = "Not a directory";
        return false;
    }
    if (!dir_is_empty(target)) {
        if (err) *err = "Directory not empty";
        return false;
    }
    dir_remove(parent_ino, name, nullptr);
    DiskInode di{};
    if (read_inode(target, di)) {
        free_inode_blocks(di);
    }
    free_inode(target);
    flush_superblock();
    return true;
}

bool OSFileSystem::list_dir(const std::string& path, std::vector<DirEntryInfo>& out, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }
    out.clear();

    uint32_t dir_ino = 0;
    if (!resolve_path(path, dir_ino, err)) return false;
    DiskInode dir{};
    if (!read_inode(dir_ino, dir) || dir.type != INODE_DIR) {
        if (err) *err = "Not a directory";
        return false;
    }

    uint32_t num_entries = static_cast<uint32_t>(dir.size / sizeof(DirEntry));
    uint32_t total_blocks = (num_entries + DIR_ENTRIES_PER_BLOCK - 1) / DIR_ENTRIES_PER_BLOCK;
    for (uint32_t b = 0; b < total_blocks; ++b) {
        uint32_t abs_blk = 0;
        if (!get_file_block(dir, b, abs_blk, false, nullptr)) continue;
        DirEntry entries[DIR_ENTRIES_PER_BLOCK];
        if (!cache_->read_block(abs_blk, entries)) return false;
        for (uint32_t k = 0; k < DIR_ENTRIES_PER_BLOCK; ++k) {
            uint32_t idx = b * DIR_ENTRIES_PER_BLOCK + k;
            if (idx >= num_entries) break;
            if (entries[k].inode_id != 0) {
                DirEntryInfo info;
                info.name.assign(entries[k].name, entries[k].name_len);
                info.inode_id = entries[k].inode_id;
                info.type = entries[k].type;
                DiskInode ci{};
                if (read_inode(entries[k].inode_id, ci)) {
                    info.size = ci.size;
                    info.blocks_used = ci.blocks_used;
                }
                out.push_back(std::move(info));
            }
        }
    }
    return true;
}

bool OSFileSystem::exists(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) return false;
    uint32_t ino = 0;
    return resolve_path(path, ino, nullptr);
}

bool OSFileSystem::write_file_atomic(const std::string& path, const void* data, size_t len, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }

    uint32_t parent_ino = 0;
    std::string name;
    if (!split_parent(path, parent_ino, name, err)) return false;
    if (name == "." || name == ".." || name.size() > MAX_NAME_LEN) {
        if (err) *err = "Invalid filename";
        return false;
    }

    uint32_t existing_ino = 0;
    uint16_t existing_type = 0;
    if (dir_lookup(parent_ino, name, existing_ino, &existing_type) && existing_type == INODE_DIR) {
        if (err) *err = "Target is a directory";
        return false;
    }

    int32_t staging_ino = alloc_inode(INODE_FILE);
    if (staging_ino < 0) {
        if (err) *err = "No free inodes";
        return false;
    }

    DiskInode new_inode{};
    read_inode(static_cast<uint32_t>(staging_ino), new_inode);
    if (!write_inode_data(new_inode, static_cast<const uint8_t*>(data), len, err)) {
        free_inode(static_cast<uint32_t>(staging_ino));
        flush_superblock();
        return false;
    }
    write_inode(static_cast<uint32_t>(staging_ino), new_inode);

    uint32_t replaced_ino = 0;
    if (!dir_add_or_replace(parent_ino, name, static_cast<uint32_t>(staging_ino), INODE_FILE, &replaced_ino, err)) {
        free_inode_blocks(new_inode);
        free_inode(static_cast<uint32_t>(staging_ino));
        flush_superblock();
        return false;
    }

    if (replaced_ino != 0) {
        DiskInode old_inode{};
        if (read_inode(replaced_ino, old_inode)) {
            free_inode_blocks(old_inode);
        }
        free_inode(replaced_ino);
    }

    flush_superblock();
    return true;
}

bool OSFileSystem::read_file(const std::string& path, std::vector<uint8_t>& out, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }

    uint32_t ino = 0;
    if (!resolve_path(path, ino, err)) return false;
    DiskInode di{};
    if (!read_inode(ino, di) || di.type != INODE_FILE) {
        if (err) *err = "Not a regular file";
        return false;
    }

    out.resize(di.size);
    uint32_t num_blocks = static_cast<uint32_t>((di.size + BLOCK_SIZE - 1) / BLOCK_SIZE);
    for (uint32_t i = 0; i < num_blocks; ++i) {
        uint32_t abs_blk = 0;
        if (!get_file_block(di, i, abs_blk, false, err)) {
            if (err && err->empty()) *err = "Corrupt file block mapping";
            return false;
        }
        uint8_t buf[BLOCK_SIZE];
        if (!cache_->read_block(abs_blk, buf)) {
            if (err) *err = "Disk read error";
            return false;
        }
        size_t offset = static_cast<size_t>(i) * BLOCK_SIZE;
        size_t chunk = std::min<size_t>(BLOCK_SIZE, di.size - offset);
        std::memcpy(out.data() + offset, buf, chunk);
    }
    return true;
}

bool OSFileSystem::read_file_text(const std::string& path, std::string& out, std::string* err) {
    std::vector<uint8_t> buf;
    if (!read_file(path, buf, err)) return false;
    out.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
    return true;
}

bool OSFileSystem::unlink(const std::string& path, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }

    uint32_t parent_ino = 0;
    std::string name;
    if (!split_parent(path, parent_ino, name, err)) return false;
    if (name == "." || name == "..") {
        if (err) *err = "Invalid filename";
        return false;
    }

    uint32_t target = 0;
    uint16_t type = 0;
    if (!dir_lookup(parent_ino, name, target, &type)) {
        if (err) *err = "File not found";
        return false;
    }
    if (type == INODE_DIR) {
        if (err) *err = "Cannot unlink directory (use rmdir)";
        return false;
    }

    dir_remove(parent_ino, name, nullptr);
    DiskInode di{};
    if (read_inode(target, di)) {
        free_inode_blocks(di);
    }
    free_inode(target);
    flush_superblock();
    return true;
}

bool OSFileSystem::stat(const std::string& path, FileStat& out, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }

    uint32_t ino = 0;
    if (!resolve_path(path, ino, err)) return false;
    DiskInode di{};
    if (!read_inode(ino, di)) return false;

    out.inode_id = di.id;
    out.type = di.type;
    out.links = di.links;
    out.size = di.size;
    out.blocks_used = di.blocks_used;
    out.ctime_ms = di.ctime_ms;
    out.mtime_ms = di.mtime_ms;
    return true;
}

FsInfo OSFileSystem::info() {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    FsInfo fi;
    if (fd_ < 0) return fi;
    fi.mounted = true;
    fi.disk_path = disk_path_;
    fi.block_size = sb_.block_size;
    fi.total_blocks = sb_.total_blocks;
    fi.free_blocks = sb_.free_blocks;
    fi.data_blocks = sb_.data_blocks;
    fi.total_inodes = sb_.total_inodes;
    fi.free_inodes = sb_.free_inodes;
    fi.inode_table_start = sb_.inode_table_start;
    fi.data_bitmap_start = sb_.data_bitmap_start;
    fi.data_start = sb_.data_start;
    if (cache_) fi.cache = cache_->stats();
    return fi;
}

void OSFileSystem::set_cache_capacity(size_t capacity_blocks) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    cache_capacity_ = capacity_blocks;
    if (cache_) cache_->resize(capacity_blocks);
}

void OSFileSystem::reset_cache_stats() {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (cache_) cache_->reset_stats();
}

bool OSFileSystem::flush() {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) return false;
    bool ok = cache_ ? cache_->flush_all() : true;
    ok = flush_superblock() && ok;
    ::fsync(fd_);
    return ok;
}

bool OSFileSystem::backup_to(const std::string& backup_path, BackupHeader* out_header, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (fd_ < 0) { if (err) *err = "Not mounted"; return false; }

    if (cache_) cache_->flush_all();
    sb_.clean_unmount = 1;
    flush_superblock();
    ::fsync(fd_);

    uint64_t disk_bytes = static_cast<uint64_t>(sb_.total_blocks) * BLOCK_SIZE;
    std::string tmp_path = backup_path + ".tmp";
    int bfd = ::open(tmp_path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (bfd < 0) {
        if (err) *err = std::string("Cannot open backup file: ") + std::strerror(errno);
        sb_.clean_unmount = 0;
        flush_superblock();
        return false;
    }

    BackupHeader hdr{};
    hdr.magic = OSFS_BACKUP_MAGIC;
    hdr.version = OSFS_VERSION;
    hdr.disk_bytes = disk_bytes;
    hdr.created_ms = common::now_ms();

    // Reserve header space
    if (!pwrite_exact(bfd, &hdr, sizeof(BackupHeader), 0)) {
        ::close(bfd);
        ::unlink(tmp_path.c_str());
        if (err) *err = "Failed writing backup header";
        return false;
    }

    std::vector<uint8_t> buf(64 * 1024);
    uint64_t pos = 0;
    uint32_t crc = 0;
    while (pos < disk_bytes) {
        size_t chunk = std::min<size_t>(buf.size(), static_cast<size_t>(disk_bytes - pos));
        if (!pread_exact(fd_, buf.data(), chunk, static_cast<off_t>(pos))) {
            ::close(bfd);
            ::unlink(tmp_path.c_str());
            if (err) *err = "Failed reading disk image for backup";
            return false;
        }
        crc = common::crc32(buf.data(), chunk, crc);
        if (!pwrite_exact(bfd, buf.data(), chunk, static_cast<off_t>(sizeof(BackupHeader) + pos))) {
            ::close(bfd);
            ::unlink(tmp_path.c_str());
            if (err) *err = "Failed writing backup data";
            return false;
        }
        pos += chunk;
    }

    hdr.crc32 = crc;
    pwrite_exact(bfd, &hdr, sizeof(BackupHeader), 0);
    ::fsync(bfd);
    ::close(bfd);

    if (::rename(tmp_path.c_str(), backup_path.c_str()) != 0) {
        if (err) *err = "Failed renaming backup file";
        ::unlink(tmp_path.c_str());
        return false;
    }

    sb_.clean_unmount = 0;
    flush_superblock();
    if (out_header) *out_header = hdr;
    return true;
}

bool OSFileSystem::restore_from(const std::string& backup_path, std::string* err) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (disk_path_.empty()) {
        if (err) *err = "No mounted disk path configured";
        return false;
    }

    int bfd = ::open(backup_path.c_str(), O_RDONLY);
    if (bfd < 0) {
        if (err) *err = std::string("Cannot open backup file: ") + std::strerror(errno);
        return false;
    }

    BackupHeader hdr{};
    if (!pread_exact(bfd, &hdr, sizeof(BackupHeader), 0) || hdr.magic != OSFS_BACKUP_MAGIC) {
        ::close(bfd);
        if (err) *err = "Invalid backup file header";
        return false;
    }

    struct stat st{};
    if (::fstat(bfd, &st) != 0 || static_cast<uint64_t>(st.st_size) != sizeof(BackupHeader) + hdr.disk_bytes) {
        ::close(bfd);
        if (err) *err = "Backup file size mismatch";
        return false;
    }

    std::string restore_tmp = disk_path_ + ".restore_tmp";
    int rfd = ::open(restore_tmp.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (rfd < 0) {
        ::close(bfd);
        if (err) *err = "Failed creating temp restore image";
        return false;
    }

    std::vector<uint8_t> buf(64 * 1024);
    uint64_t pos = 0;
    uint32_t crc = 0;
    while (pos < hdr.disk_bytes) {
        size_t chunk = std::min<size_t>(buf.size(), static_cast<size_t>(hdr.disk_bytes - pos));
        if (!pread_exact(bfd, buf.data(), chunk, static_cast<off_t>(sizeof(BackupHeader) + pos))) {
            ::close(bfd);
            ::close(rfd);
            ::unlink(restore_tmp.c_str());
            if (err) *err = "Failed reading backup payload";
            return false;
        }
        crc = common::crc32(buf.data(), chunk, crc);
        if (!pwrite_exact(rfd, buf.data(), chunk, static_cast<off_t>(pos))) {
            ::close(bfd);
            ::close(rfd);
            ::unlink(restore_tmp.c_str());
            if (err) *err = "Failed writing restored disk";
            return false;
        }
        pos += chunk;
    }
    ::close(bfd);

    if (crc != hdr.crc32) {
        ::close(rfd);
        ::unlink(restore_tmp.c_str());
        if (err) *err = "Backup CRC32 verification failed (corrupted backup)";
        return false;
    }

    ::fsync(rfd);
    ::close(rfd);

    std::string target_disk = disk_path_;
    size_t cap = cache_capacity_;
    unmount();

    if (::rename(restore_tmp.c_str(), target_disk.c_str()) != 0) {
        ::unlink(restore_tmp.c_str());
        if (err) *err = "Failed replacing disk image";
        return false;
    }

    return mount(target_disk, cap, err);
}

void OSFileSystem::set_trace_recording(bool enabled) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (cache_) cache_->set_trace_recording(enabled);
}

std::vector<BlockAccessOp> OSFileSystem::get_recorded_trace() {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    if (!cache_) return {};
    return cache_->get_trace();
}

std::vector<CacheBenchPoint> OSFileSystem::benchmark_cache_capacities(
    const std::vector<BlockAccessOp>& trace,
    const std::vector<size_t>& capacities) {
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    std::vector<CacheBenchPoint> results;
    if (fd_ < 0 || trace.empty()) return results;

    char tmpl[] = "/tmp/osfs_cache_bench_XXXXXX";
    int tmp_fd = ::mkstemp(tmpl);
    if (tmp_fd < 0) return results;
    ::ftruncate(tmp_fd, static_cast<off_t>(sb_.total_blocks) * BLOCK_SIZE);

    uint8_t blk[BLOCK_SIZE] = {0};
    for (size_t cap : capacities) {
        BlockCache sim(tmp_fd, cap);
        for (const auto& op : trace) {
            if (op.block_id >= sb_.total_blocks) continue;
            if (op.is_write) sim.write_block(op.block_id, blk);
            else sim.read_block(op.block_id, blk);
        }
        sim.flush_all();
        CacheStats st = sim.stats();
        CacheBenchPoint pt;
        pt.capacity_blocks = cap;
        pt.hits = st.hits;
        pt.misses = st.misses;
        pt.evictions = st.evictions;
        pt.writebacks = st.writebacks;
        pt.hit_rate = st.hit_rate();
        results.push_back(pt);
    }

    ::close(tmp_fd);
    ::unlink(tmpl);
    return results;
}

} // namespace osfs
