#include "string_table.h"
#include "util.h"
#include <cstdio>
#include <cstring>

namespace zato {

namespace {
const std::string kEmpty;
}

bool StringTable::loadFromFile(const char* path) {
    entries.clear();
    std::vector<uint8_t> buf = readMaybeObfuscatedFile(path);
    if (buf.size() < 8) return false;
    uint32_t count = 0;
    if (std::memcmp(buf.data(), "ZSTR", 4) != 0) return false;
    std::memcpy(&count, buf.data() + 4, 4);
    size_t off = 8;
    if (count > (buf.size() - off) / 4) return false;
    entries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t len = 0;
        if (off + 4 > buf.size()) {
            logLine("[zstr] truncated string header at %u/%u (%s)", i, count, path);
            entries.clear();
            return false;
        }
        std::memcpy(&len, buf.data() + off, 4);
        off += 4;
        if (len > (1u << 20) || off + len > buf.size()) {
            logLine("[zstr] truncated string payload at %u/%u len=%u (%s)", i, count, len, path);
            entries.clear();
            return false;
        }
        entries.emplace_back(reinterpret_cast<const char*>(buf.data()) + off, len);
        off += len;
    }
    return entries.size() == count;
}

const std::string& StringTable::get(uint32_t idx) const {
    return idx < entries.size() ? entries[idx] : kEmpty;
}

bool UiText::load(const char* romfs_prefix) {
    std::string p(romfs_prefix);
    bool a = en.loadFromFile((p + "/ui_en.zstr").c_str());
    bool b = zh.loadFromFile((p + "/ui_zh.zstr").c_str());
    return a && b;
}

const std::string& UiText::get(int idx, LangMode mode) const {
    if (idx < 0) return kEmpty;
    const StringTable& t = (mode == LangMode::EN_ONLY) ? en : zh;
    return t.get(static_cast<uint32_t>(idx));
}

} // namespace zato
