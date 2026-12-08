#include "osfs/fs.hpp"
#include "common/crc32.hpp"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>
#include <unistd.h>

#define REQUIRE(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAILED at line " << __LINE__ << ": " << #cond << "\n"; \
        std::exit(1); \
    } \
} while (0)

int main() {
    std::string disk = "/tmp/test_osfs_disk.img";
    std::string bkp = "/tmp/test_osfs_bkp.osbk";
    ::unlink(disk.c_str());
    ::unlink(bkp.c_str());

    osfs::OSFileSystem fs;
    std::string err;
    REQUIRE(fs.format(disk, 4, 512, &err)); // 4 MB disk (1024 blocks)
    REQUIRE(fs.mount(disk, 32, &err));

    // 1. Multi-level directories & path resolution
    REQUIRE(fs.mkdir_p("/jobs/100/tiles", &err));
    REQUIRE(fs.exists("/jobs/100/tiles"));
    REQUIRE(!fs.rmdir("/jobs/100", &err)); // non-empty must fail

    // 2. Large file (indirect1) + persistence across remount
    std::vector<uint8_t> big(120 * 1024);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>((i * 131 + 7) & 0xFF);
    REQUIRE(fs.write_file_atomic("/jobs/100/result.bin", big, &err));

    std::vector<uint8_t> check;
    REQUIRE(fs.read_file("/jobs/100/result.bin", check, &err));
    REQUIRE(check == big);

    REQUIRE(fs.unmount());
    REQUIRE(fs.mount(disk, 32, &err));
    check.clear();
    REQUIRE(fs.read_file("/jobs/100/result.bin", check, &err));
    REQUIRE(check == big);
    std::cout << "[PASS] Multi-level directories, indirect1 file, and remount persistence\n";

    // 3. ENOSPC atomic rollback test
    std::vector<uint8_t> small_orig(16384, 0xAB);
    REQUIRE(fs.write_file_atomic("/keep.bin", small_orig, &err));
    auto before_info = fs.info();

    std::vector<uint8_t> too_big(8 * 1024 * 1024, 0xCD); // larger than 4MB disk
    REQUIRE(!fs.write_file_atomic("/keep.bin", too_big, &err));
    auto after_info = fs.info();
    REQUIRE(before_info.free_blocks == after_info.free_blocks);
    REQUIRE(before_info.free_inodes == after_info.free_inodes);

    std::vector<uint8_t> keep_read;
    REQUIRE(fs.read_file("/keep.bin", keep_read, &err));
    REQUIRE(keep_read == small_orig);
    std::cout << "[PASS] ENOSPC atomic rollback preserved /keep.bin and leaked 0 blocks\n";

    // 4. Backup & Restore verification
    osfs::BackupHeader bhdr{};
    REQUIRE(fs.backup_to(bkp, &bhdr, &err));
    REQUIRE(bhdr.crc32 != 0);
    REQUIRE(fs.unlink("/jobs/100/result.bin", &err));
    REQUIRE(!fs.exists("/jobs/100/result.bin"));

    REQUIRE(fs.restore_from(bkp, &err));
    REQUIRE(fs.exists("/jobs/100/result.bin"));
    std::vector<uint8_t> restored;
    REQUIRE(fs.read_file("/jobs/100/result.bin", restored, &err));
    REQUIRE(restored == big);
    std::cout << "[PASS] Full disk backup (CRC32=" << bhdr.crc32 << ") and restore verified\n";

    // 5. LRU Block Cache capacity comparison
    std::vector<osfs::BlockAccessOp> trace;
    for (int round = 0; round < 20; ++round) {
        for (uint32_t b = 10; b < 42; ++b) trace.push_back({b, false});
        for (uint32_t b = 10; b < 18; ++b) trace.push_back({b, true});
    }
    auto pts = fs.benchmark_cache_capacities(trace, {4, 8, 16, 32, 64});
    REQUIRE(pts.size() == 5);
    REQUIRE(pts.back().hit_rate > pts.front().hit_rate);
    for (const auto& p : pts) {
        std::cout << "  Cache cap=" << p.capacity_blocks << " hits=" << p.hits
                  << " misses=" << p.misses << " hit_rate=" << (p.hit_rate * 100.0) << "%\n";
    }
    std::cout << "[PASS] LRU block cache benchmark verified\n";

    fs.unmount();
    ::unlink(disk.c_str());
    ::unlink(bkp.c_str());
    return 0;
}
