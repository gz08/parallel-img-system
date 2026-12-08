#include "img/image.hpp"
#include <algorithm>
#include <cmath>
#include <cctype>

namespace img {

std::string op_to_string(ImageOp op) {
    switch (op) {
        case ImageOp::GRAYSCALE: return "grayscale";
        case ImageOp::INVERT: return "invert";
        case ImageOp::GAUSSIAN_BLUR: return "gaussian_blur";
        case ImageOp::BOX_BLUR: return "box_blur";
        case ImageOp::SHARPEN: return "sharpen";
        case ImageOp::SOBEL_EDGE: return "sobel_edge";
        case ImageOp::SEPIA: return "sepia";
        case ImageOp::BRIGHTNESS_CONTRAST: return "brightness_contrast";
    }
    return "grayscale";
}

bool parse_op(const std::string& name, ImageOp& out) {
    std::string s = name;
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s == "grayscale" || s == "gray") { out = ImageOp::GRAYSCALE; return true; }
    if (s == "invert" || s == "negate") { out = ImageOp::INVERT; return true; }
    if (s == "gaussian_blur" || s == "blur" || s == "gaussian") { out = ImageOp::GAUSSIAN_BLUR; return true; }
    if (s == "box_blur") { out = ImageOp::BOX_BLUR; return true; }
    if (s == "sharpen") { out = ImageOp::SHARPEN; return true; }
    if (s == "sobel_edge" || s == "sobel" || s == "edge") { out = ImageOp::SOBEL_EDGE; return true; }
    if (s == "sepia") { out = ImageOp::SEPIA; return true; }
    if (s == "brightness_contrast" || s == "contrast" || s == "bright") { out = ImageOp::BRIGHTNESS_CONTRAST; return true; }
    return false;
}

int op_halo_radius(ImageOp op) {
    switch (op) {
        case ImageOp::GAUSSIAN_BLUR:
        case ImageOp::BOX_BLUR:
            return 2;
        case ImageOp::SHARPEN:
        case ImageOp::SOBEL_EDGE:
            return 1;
        default:
            return 0;
    }
}

static inline int clamp_int(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint8_t clamp_u8(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

void apply_filter_tile(
    ImageOp op,
    int full_w, int full_h,
    int tile_x, int tile_y, int tile_w, int tile_h,
    int rx0, int ry0, int rw, int rh,
    const uint8_t* halo_rgb,
    uint8_t* out_tile_rgb)
{
    (void)rh;
    auto sample = [&](int gx, int gy, int c) -> int {
        int cx = clamp_int(gx, 0, full_w - 1);
        int cy = clamp_int(gy, 0, full_h - 1);
        int lx = cx - rx0;
        int ly = cy - ry0;
        return halo_rgb[(static_cast<size_t>(ly) * rw + lx) * 3 + c];
    };

    auto sample_luma = [&](int gx, int gy) -> int {
        int r = sample(gx, gy, 0);
        int g = sample(gx, gy, 1);
        int b = sample(gx, gy, 2);
        return (299 * r + 587 * g + 114 * b + 500) / 1000;
    };

    static const int GAUSS5[5][5] = {
        {1,  4,  6,  4, 1},
        {4, 16, 24, 16, 4},
        {6, 24, 36, 24, 6},
        {4, 16, 24, 16, 4},
        {1,  4,  6,  4, 1},
    };

    for (int ly = 0; ly < tile_h; ++ly) {
        int gy = tile_y + ly;
        for (int lx = 0; lx < tile_w; ++lx) {
            int gx = tile_x + lx;
            uint8_t* dst = out_tile_rgb + (static_cast<size_t>(ly) * tile_w + lx) * 3;

            switch (op) {
                case ImageOp::GRAYSCALE: {
                    int y = sample_luma(gx, gy);
                    dst[0] = dst[1] = dst[2] = static_cast<uint8_t>(y);
                    break;
                }
                case ImageOp::INVERT: {
                    dst[0] = static_cast<uint8_t>(255 - sample(gx, gy, 0));
                    dst[1] = static_cast<uint8_t>(255 - sample(gx, gy, 1));
                    dst[2] = static_cast<uint8_t>(255 - sample(gx, gy, 2));
                    break;
                }
                case ImageOp::GAUSSIAN_BLUR: {
                    for (int c = 0; c < 3; ++c) {
                        int sum = 0;
                        for (int ky = -2; ky <= 2; ++ky) {
                            for (int kx = -2; kx <= 2; ++kx) {
                                sum += sample(gx + kx, gy + ky, c) * GAUSS5[ky + 2][kx + 2];
                            }
                        }
                        dst[c] = clamp_u8((sum + 128) / 256);
                    }
                    break;
                }
                case ImageOp::BOX_BLUR: {
                    for (int c = 0; c < 3; ++c) {
                        int sum = 0;
                        for (int ky = -2; ky <= 2; ++ky) {
                            for (int kx = -2; kx <= 2; ++kx) {
                                sum += sample(gx + kx, gy + ky, c);
                            }
                        }
                        dst[c] = clamp_u8((sum + 12) / 25);
                    }
                    break;
                }
                case ImageOp::SHARPEN: {
                    for (int c = 0; c < 3; ++c) {
                        int val = 5 * sample(gx, gy, c)
                                - sample(gx - 1, gy, c)
                                - sample(gx + 1, gy, c)
                                - sample(gx, gy - 1, c)
                                - sample(gx, gy + 1, c);
                        dst[c] = clamp_u8(val);
                    }
                    break;
                }
                case ImageOp::SOBEL_EDGE: {
                    int p00 = sample_luma(gx - 1, gy - 1);
                    int p01 = sample_luma(gx,     gy - 1);
                    int p02 = sample_luma(gx + 1, gy - 1);
                    int p10 = sample_luma(gx - 1, gy);
                    int p12 = sample_luma(gx + 1, gy);
                    int p20 = sample_luma(gx - 1, gy + 1);
                    int p21 = sample_luma(gx,     gy + 1);
                    int p22 = sample_luma(gx + 1, gy + 1);

                    int gx_val = -p00 + p02 - 2 * p10 + 2 * p12 - p20 + p22;
                    int gy_val = -p00 - 2 * p01 - p02 + p20 + 2 * p21 + p22;
                    int mag = static_cast<int>(std::sqrt(static_cast<double>(gx_val * gx_val + gy_val * gy_val)) + 0.5);
                    uint8_t v = clamp_u8(mag);
                    dst[0] = dst[1] = dst[2] = v;
                    break;
                }
                case ImageOp::SEPIA: {
                    int r = sample(gx, gy, 0);
                    int g = sample(gx, gy, 1);
                    int b = sample(gx, gy, 2);
                    int nr = (393 * r + 769 * g + 189 * b + 500) / 1000;
                    int ng = (349 * r + 686 * g + 168 * b + 500) / 1000;
                    int nb = (272 * r + 534 * g + 131 * b + 500) / 1000;
                    dst[0] = clamp_u8(nr);
                    dst[1] = clamp_u8(ng);
                    dst[2] = clamp_u8(nb);
                    break;
                }
                case ImageOp::BRIGHTNESS_CONTRAST: {
                    for (int c = 0; c < 3; ++c) {
                        int v = sample(gx, gy, c);
                        int out_v = ((v - 128) * 5) / 4 + 128 + 20;
                        dst[c] = clamp_u8(out_v);
                    }
                    break;
                }
            }
        }
    }
}

Image apply_filter_full(ImageOp op, const Image& src) {
    Image out;
    out.width = src.width;
    out.height = src.height;
    out.channels = 3;
    out.pixels.resize(src.pixels.size());
    apply_filter_tile(
        op,
        src.width, src.height,
        0, 0, src.width, src.height,
        0, 0, src.width, src.height,
        src.pixels.data(),
        out.pixels.data());
    return out;
}

} // namespace img
