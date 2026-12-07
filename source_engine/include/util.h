#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace zato {

// ---- logging -------------------------------------------------------------
void logInit();
void logLine(const char* fmt, ...);
const std::vector<std::string>& logTail();

// ---- UTF-8 helpers -------------------------------------------------------
void utf8Decode(const std::string& s, std::vector<uint32_t>& out);
void utf8Append(std::string& s, uint32_t cp);
std::string utf8Truncate(const std::string& s, size_t max_bytes);

// ---- optional lightweight asset obfuscation -------------------------------
// Files written by tools/script_compiler.py may be wrapped as:
//   "ZOBF" | u32 raw_len | raw bytes XOR keystream(xorshift64*, length-seeded)
// Plain files (no "ZOBF" magic) are returned untouched (100% backward compatible).
namespace obf {
constexpr uint64_t kSeed       = 0x9E3779B97F4A7C15ULL;
constexpr uint64_t kMultiplier = 0x2545F4914F6CDD1DULL;
inline uint64_t nextKeystreamByte(uint64_t& s) {
    s ^= s >> 12;
    s ^= s << 25;
    s ^= s >> 27;
    return (s * kMultiplier) & 0xFFu;
}
} // namespace obf

inline void deobfuscateInPlace(std::vector<uint8_t>& buf) {
    if (buf.size() < 8) return;
    if (std::memcmp(buf.data(), "ZOBF", 4) != 0) return; // plain file
    uint32_t raw_len = 0;
    std::memcpy(&raw_len, buf.data() + 4, 4);
    if (static_cast<size_t>(raw_len) + 8 != buf.size()) return; // length mismatch: treat as plain
    uint64_t s = obf::kSeed ^ static_cast<uint64_t>(raw_len);
    for (uint32_t i = 0; i < raw_len; ++i) {
        buf[i] = static_cast<uint8_t>(buf[8 + i] ^ obf::nextKeystreamByte(s));
    }
    buf.resize(raw_len);
}

inline std::vector<uint8_t> readMaybeObfuscatedFile(const std::string& path) {
    std::vector<uint8_t> buf;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return buf;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz > 0) {
        buf.resize(static_cast<size_t>(sz));
        if (std::fread(buf.data(), 1, buf.size(), f) != buf.size()) buf.clear();
    }
    std::fclose(f);
    deobfuscateInPlace(buf);
    return buf;
}

} // namespace zato
