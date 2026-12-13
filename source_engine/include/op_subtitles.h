#pragma once
#include "font.h"
#include "zato_types.h"

namespace zato {
class OpSubtitles {
    struct Cue { uint32_t start, stop; std::string en, zh; };
    std::vector<Cue> cues_;
public:
    bool load(const char* path);
    void draw(FontAtlas& font, uint32_t ms, LangMode lang) const;
};
}
