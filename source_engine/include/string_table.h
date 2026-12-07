#pragma once
#include "zato_types.h"
#include <cstdint>
#include <string>
#include <vector>

namespace zato {

// 'ZSTR' table: magic + u32 count + [u32 len + utf8 bytes]...
struct StringTable {
    std::vector<std::string> entries;
    bool loadFromFile(const char* path);
    const std::string& get(uint32_t idx) const;
    size_t size() const { return entries.size(); }
};

// Bilingual UI string table (baked from tools/ui_strings.py)
struct UiText {
    StringTable en;
    StringTable zh;
    bool load(const char* romfs_prefix);
    const std::string& get(int idx, LangMode mode) const;
};

} // namespace zato
