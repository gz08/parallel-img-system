#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace common {

uint32_t crc32(const void* data, size_t len, uint32_t seed = 0);
uint32_t crc32(const std::vector<uint8_t>& buf);
uint32_t crc32(const std::string& s);

int64_t now_ms();
int64_t now_us();

std::string base64_encode(const uint8_t* data, size_t len);
std::vector<uint8_t> base64_decode(const std::string& in);

std::string random_token(size_t hex_len = 32);

} // namespace common
