#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace img {

enum class ImageOp : uint32_t {
    GRAYSCALE = 0,
    INVERT = 1,
    GAUSSIAN_BLUR = 2,
    BOX_BLUR = 3,
    SHARPEN = 4,
    SOBEL_EDGE = 5,
    SEPIA = 6,
    BRIGHTNESS_CONTRAST = 7,
};

struct Image {
    int width = 0;
    int height = 0;
    int channels = 3; // Standardized RGB (3 bytes per pixel)
    std::vector<uint8_t> pixels;

    bool valid() const {
        return width > 0 && height > 0 && channels == 3 &&
               pixels.size() == static_cast<size_t>(width) * height * 3;
    }
};

std::string op_to_string(ImageOp op);
bool parse_op(const std::string& name, ImageOp& out);
int op_halo_radius(ImageOp op);

bool decode_image(const uint8_t* data, size_t len, Image& out, std::string* err = nullptr);
bool encode_png(const Image& img, std::vector<uint8_t>& out, std::string* err = nullptr);
bool encode_png_rect(int w, int h, const uint8_t* rgb, std::vector<uint8_t>& out, std::string* err = nullptr);

std::vector<uint8_t> extract_subrect(const Image& img, int rx0, int ry0, int rw, int rh);

void apply_filter_tile(
    ImageOp op,
    int full_w, int full_h,
    int tile_x, int tile_y, int tile_w, int tile_h,
    int rx0, int ry0, int rw, int rh,
    const uint8_t* halo_rgb,
    uint8_t* out_tile_rgb);

Image apply_filter_full(ImageOp op, const Image& src);

} // namespace img
