#include "poem_overlay.h"
#include <algorithm>
#include <cmath>

namespace zato {
// Line entrances follow the phrase onsets of the two Russian recordings.
// The second script card replaces the Russian verse with the English reading.
void drawPoem(FontAtlas& font, int poem, float seconds, float eye,
              const std::string& text, bool bottom) {
    static const float first[] = {.33f,2.99f,5.40f,7.84f,10.93f,13.30f,15.72f,18.05f};
    static const float second[] = {.40f,2.70f,5.58f,7.74f,10.27f,12.81f,
                                  15.20f,17.25f,19.79f,22.54f,25.08f,27.96f};
    const int n = poem == 1 ? 8 : 12;
    const float* starts = poem == 1 ? first : second;
    float cx = bottom ? 160 : 200 + roundf(-3*eye);
    C2D_DrawRectSolid(0,0,.1f,bottom ? 320 : 400,240,C2D_Color32(11,11,13,255));
    if (!bottom) {
        for (int i=0; i<48; ++i) {
            float x = fmodf(400+i*139+seconds*(2+i%3)+eye*(3.2f-2.8f*(i%3)),400.f);
            float y = fmodf(i*71+seconds*(5+i%6),240.f);
            C2D_DrawRectSolid(roundf(x),roundf(y),.2f,1+(i%2),1+(i%2),C2D_Color32(230,226,216,64));
        }
    }
    std::vector<std::pair<int, std::string>> rows;
    int si = font.sizeIndex(n == 8 ? 14 : 12);
    for (size_t pos = 0, i = 0; pos < text.size() && i < size_t(n);) {
        size_t end = text.find('\n', pos);
        if (end != pos) {
            std::vector<std::string> wrapped;
            font.wrap(text.substr(pos, end-pos), si, bottom ? 304 : 380, wrapped);
            for (auto& row : wrapped) rows.emplace_back(i, std::move(row));
            ++i;
        } else rows.emplace_back(-1, "");
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    float step = std::min(n == 8 ? 20.f : 16.f, 224.f / std::max<size_t>(1, rows.size()));
    float y = (240 - rows.size()*step) * .5f;
    for (const auto& [cue, row] : rows) {
        if (cue >= 0) {
            float alpha = bottom ? std::clamp((seconds-starts[cue])/.42f,0.f,1.f) : 1.f;
            if (alpha > 0) font.drawCentered(cx, y, si, row,
                C2D_Color32(230,226,216,uint8_t(alpha*255)), .6f, !bottom);
        }
        y += step;
    }
}
}
