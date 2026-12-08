#include "img/image.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

#define REQUIRE(cond) do { \
    if (!(cond)) { \
        std::cerr << "FAILED at line " << __LINE__ << ": " << #cond << "\n"; \
        std::exit(1); \
    } \
} while (0)

int main() {
    img::Image src;
    src.width = 197;
    src.height = 143;
    src.channels = 3;
    src.pixels.resize(static_cast<size_t>(src.width) * src.height * 3);
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            size_t idx = (static_cast<size_t>(y) * src.width + x) * 3;
            src.pixels[idx + 0] = static_cast<uint8_t>((x * 7 + y * 3) & 0xFF);
            src.pixels[idx + 1] = static_cast<uint8_t>((x * 5 ^ y * 11) & 0xFF);
            src.pixels[idx + 2] = static_cast<uint8_t>((x * 13 + y * 17) & 0xFF);
        }
    }

    std::vector<img::ImageOp> ops = {
        img::ImageOp::GRAYSCALE,
        img::ImageOp::INVERT,
        img::ImageOp::GAUSSIAN_BLUR,
        img::ImageOp::BOX_BLUR,
        img::ImageOp::SHARPEN,
        img::ImageOp::SOBEL_EDGE,
        img::ImageOp::SEPIA,
        img::ImageOp::BRIGHTNESS_CONTRAST,
    };

    const int tile_size = 64;
    for (auto op : ops) {
        img::Image serial = img::apply_filter_full(op, src);
        img::Image tiled;
        tiled.width = src.width;
        tiled.height = src.height;
        tiled.channels = 3;
        tiled.pixels.assign(serial.pixels.size(), 0);

        int halo = img::op_halo_radius(op);
        for (int y = 0; y < src.height; y += tile_size) {
            int h = std::min(tile_size, src.height - y);
            for (int x = 0; x < src.width; x += tile_size) {
                int w = std::min(tile_size, src.width - x);
                int rx0 = std::max(0, x - halo);
                int ry0 = std::max(0, y - halo);
                int rx1 = std::min(src.width, x + w + halo);
                int ry1 = std::min(src.height, y + h + halo);
                int rw = rx1 - rx0;
                int rh = ry1 - ry0;

                auto sub = img::extract_subrect(src, rx0, ry0, rw, rh);
                std::vector<uint8_t> out_tile(static_cast<size_t>(w) * h * 3);
                img::apply_filter_tile(op, src.width, src.height, x, y, w, h, rx0, ry0, rw, rh, sub.data(), out_tile.data());

                for (int row = 0; row < h; ++row) {
                    std::memcpy(
                        tiled.pixels.data() + (static_cast<size_t>(y + row) * tiled.width + x) * 3,
                        out_tile.data() + static_cast<size_t>(row) * w * 3,
                        static_cast<size_t>(w) * 3);
                }
            }
        }

        REQUIRE(serial.pixels == tiled.pixels);
        std::cout << "[PASS] Tiled == Serial exact match (0 pixel diff) for op=" << img::op_to_string(op)
                  << " (halo=" << halo << ")\n";
    }
    return 0;
}
