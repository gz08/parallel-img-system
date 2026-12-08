#include "img/image.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

static bool load(const char* path, img::Image& image) {
    std::ifstream stream(path, std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    return !bytes.empty() && img::decode_image(bytes.data(), bytes.size(), image);
}

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Usage: image_reference <input> <operation> <actual.png>\n";
        return 1;
    }
    img::Image source, actual;
    img::ImageOp op;
    if (!load(argv[1], source) || !img::parse_op(argv[2], op) || !load(argv[3], actual)) return 1;
    auto expected = img::apply_filter_full(op, source);
    if (expected.width != actual.width || expected.height != actual.height || expected.pixels != actual.pixels) {
        std::cerr << "FAIL: downloaded image differs from full-image serial reference\n";
        return 1;
    }
    std::cout << "[PASS] Downloaded " << argv[2] << " image equals serial reference (0 pixel diff)\n";
}
