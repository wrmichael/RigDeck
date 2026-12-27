// SHA-256 (FIPS 180-4), small and host-testable: used for the BBS login passwords (salted hashes in settings).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace sha256 {
void hash(const void* data, size_t n, uint8_t out[32]);
std::string hex(const std::string& s);      // lower-case hex of the hash of s
}
