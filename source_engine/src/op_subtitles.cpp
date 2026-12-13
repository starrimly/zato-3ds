#include "op_subtitles.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace zato {
bool OpSubtitles::load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    uint8_t buf[4096];
    size_t len = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (len < 4 || len == sizeof buf || memcmp(buf, "ZSUB", 4)) return false;
    cues_.clear();
    for (size_t at = 4; at < len;) {
        if (len - at < 10) return false;
        Cue c;
        memcpy(&c.start, buf + at, 4);
        memcpy(&c.stop, buf + at + 4, 4);
        at += 8;
        if (c.start >= c.stop || (!cues_.empty() && c.start < cues_.back().stop)) return false;
        for (auto* s : {&c.en, &c.zh}) {
            if (at == len) return false;
            size_t n = buf[at++];
            if (!n || n > len - at) return false;
            s->assign(reinterpret_cast<char*>(buf + at), n);
            at += n;
        }
        cues_.push_back(std::move(c));
    }
    return !cues_.empty();
}

void OpSubtitles::draw(FontAtlas& font, uint32_t ms, LangMode lang) const {
    for (const Cue& c : cues_) {
        if (ms < c.start) break;
        if (ms >= c.stop) continue;
        float a = std::min(1.f, std::min(ms - c.start, c.stop - ms) / 100.f);
        std::string text = lang == LangMode::ZH_ONLY ? c.zh : c.en;
        if (lang == LangMode::BILINGUAL) text += "\n" + c.zh;
        std::vector<std::string> lines;
        int si = font.sizeIndex(12);
        font.wrap(text, si, 376, lines);
        float y = 232.f - 16.f * lines.size();
        for (int i = 0; i < 4; ++i)
            C2D_DrawRectSolid(0, y - 16 + i*4, .92f, 400, 4, C2D_Color32(11,11,13,uint8_t(40*i*a)));
        C2D_DrawRectSolid(0, y, .92f, 400, 240-y, C2D_Color32(11,11,13,uint8_t(160*a)));
        for (const auto& line : lines) {
            font.drawCentered(200, roundf(y), si, line, C2D_Color32(230,226,216,uint8_t(255*a)), .95f, true);
            y += 16;
        }
        break;
    }
}
}
