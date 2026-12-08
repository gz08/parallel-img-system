#include "img/image.hpp"
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace img {

bool decode_image(const uint8_t* data, size_t len, Image& out, std::string* err) {
    if (!data || len == 0) {
        if (err) *err = "Empty image buffer";
        return false;
    }
    int w = 0, h = 0, comp = 0;
    unsigned char* raw = stbi_load_from_memory(data, static_cast<int>(len), &w, &h, &comp, 3);
    if (!raw) {
        if (err) *err = std::string("stbi_load_from_memory failed: ") +
                        (stbi_failure_reason() ? stbi_failure_reason() : "unknown");
        return false;
    }
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        stbi_image_free(raw);
        if (err) *err = "Image dimensions out of supported bounds (1..8192)";
        return false;
    }
    out.width = w;
    out.height = h;
    out.channels = 3;
    out.pixels.assign(raw, raw + static_cast<size_t>(w) * h * 3);
    stbi_image_free(raw);
    return true;
}

static void png_write_cb(void* ctx, void* data, int size) {
    auto* vec = static_cast<std::vector<uint8_t>*>(ctx);
    const auto* bytes = static_cast<const uint8_t*>(data);
    vec->insert(vec->end(), bytes, bytes + size);
}

bool encode_png_rect(int w, int h, const uint8_t* rgb, std::vector<uint8_t>& out, std::string* err) {
    if (w <= 0 || h <= 0 || !rgb) {
        if (err) *err = "Invalid image rectangle";
        return false;
    }
    out.clear();
    int ok = stbi_write_png_to_func(png_write_cb, &out, w, h, 3, rgb, w * 3);
    if (!ok) {
        if (err) *err = "PNG encoding failed";
        return false;
    }
    return true;
}

bool encode_png(const Image& img, std::vector<uint8_t>& out, std::string* err) {
    if (!img.valid()) {
        if (err) *err = "Invalid image";
        return false;
    }
    return encode_png_rect(img.width, img.height, img.pixels.data(), out, err);
}

std::vector<uint8_t> extract_subrect(const Image& img, int rx0, int ry0, int rw, int rh) {
    std::vector<uint8_t> sub(static_cast<size_t>(rw) * rh * 3);
    for (int row = 0; row < rh; ++row) {
        const uint8_t* src_row = img.pixels.data() + (static_cast<size_t>(ry0 + row) * img.width + rx0) * 3;
        uint8_t* dst_row = sub.data() + static_cast<size_t>(row) * rw * 3;
        std::memcpy(dst_row, src_row, static_cast<size_t>(rw) * 3);
    }
    return sub;
}

} // namespace img
