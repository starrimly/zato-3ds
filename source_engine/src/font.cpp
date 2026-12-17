#include "font.h"
#include "util.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>

namespace zato {

namespace {
inline bool isCJK(uint32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x3000 && cp <= 0x303F);
}

// Treat opening marks, their base character and closing marks as a single wrap unit.
inline bool isNoLineStartPunct(uint32_t cp) {
    switch (cp) {
        case 0x3001: // 、
        case 0x3002: // 。
        case 0xFF0C: // ，
        case 0xFF0E: // ．
        case 0xFF01: // ！
        case 0xFF1F: // ？
        case 0xFF1B: // ；
        case 0xFF1A: // ：
        case 0x2026: // …
        case 0x2014: // —
        case 0xFF09: // ）
        case 0x3009: // 〉
        case 0x300B: // 》
        case 0x300D: // 」
        case 0x300F: // 』
        case 0x3011: // 】
        case 0x3015: // 〕
        case 0x2019: // ’
        case 0x201D: // ”
        case 0x3005: // 々
            return true;
        default:
            return false;
    }
}

inline bool isNoLineEndPunct(uint32_t cp) {
    switch (cp) {
        case 0xFF08: // （
        case 0x300A: // 《
        case 0x3010: // 【
        case 0x201C: // “
        case 0x2018: // ‘
        case 0x300C: // 「
        case 0x300E: // 『
        case 0x3008: // 〈
        case 0x3014: // 〔
        case 0xFF3B: // ［
            return true;
        default:
            return false;
    }
}
} // namespace

bool FontAtlas::load(const char* bin_path, const char* atlas_fmt) {
    shutdown();
    FILE* f = fopen(bin_path, "rb");
    if (!f) return false;
    char magic[4];
    uint32_t ver = 0, pages = 0, n_sizes = 0, n_glyphs = 0;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "ZFNT", 4) != 0 ||
        fread(&ver, 4, 1, f) != 1 || fread(&pages, 4, 1, f) != 1 ||
        fread(&n_sizes, 4, 1, f) != 1 || fread(&n_glyphs, 4, 1, f) != 1 || ver != 1 ||
        pages == 0 || pages > 16 || n_sizes == 0 || n_sizes > 32 || !n_glyphs || n_glyphs > 200000) {
        logLine("[font] invalid ZFNT header (ver=%u pages=%u sizes=%u glyphs=%u)",
                ver, pages, n_sizes, n_glyphs);
        fclose(f);
        return false;
    }
    sizes_.resize(n_sizes);
    for (uint32_t i = 0; i < n_sizes; ++i) {
        uint8_t b[4] = {0, 0, 0, 0};
        if (fread(b, 1, 4, f) != 4) { fclose(f); return false; }
        sizes_[i] = {b[0], b[1], b[2], b[3]};
    }
    glyphs_.resize(n_glyphs);
    for (uint32_t i = 0; i < n_glyphs; ++i) {
        uint8_t rec[19];
        if (fread(rec, 1, sizeof(rec), f) != sizeof(rec)) { fclose(f); return false; }
        Glyph& g = glyphs_[i];
        memcpy(&g.cp, rec + 0, 4);
        g.size_idx = rec[4];
        g.page     = rec[5];
        memcpy(&g.x, rec + 6, 2);
        memcpy(&g.y, rec + 8, 2);
        memcpy(&g.w, rec + 10, 2);
        memcpy(&g.h, rec + 12, 2);
        memcpy(&g.adv64, rec + 14, 2);
        g.xoff = static_cast<int8_t>(rec[16]);
        g.yoff = static_cast<int8_t>(rec[17]);
    }
    fclose(f);

    for (uint32_t p = 0; p < pages; ++p) {
        char path[160];
        snprintf(path, sizeof(path), atlas_fmt, static_cast<int>(p));
        C2D_SpriteSheet sheet = C2D_SpriteSheetLoad(path);
        if (!sheet) {
            logLine("[font] failed to load atlas page %s", path);
            return false;
        }
        sheets_.push_back(sheet);
        C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
        if (!img.tex || !img.subtex || !img.subtex->width || !img.subtex->height) return false;
        page_tex_.push_back(img.tex);
        page_base_.push_back(*img.subtex);
        page_w_.push_back(static_cast<float>(img.subtex->width));
        page_h_.push_back(static_cast<float>(img.subtex->height));
    }

    // All font atlas pages use point sampling: glyphs are pre-rasterized at
    // exact physical pixel resolution, so any GPU_LINEAR filtering only smears
    // the pixel grid. NEAREST everywhere, wide mode included.
    for (C3D_Tex* t : page_tex_)
        C3D_TexSetFilter(t, GPU_NEAREST, GPU_NEAREST);

    if (pages == 0) { logLine("[font] no atlas pages"); return false; }

    subtex_.resize(n_glyphs);
    lookup_.reserve(n_glyphs * 2);
    for (uint32_t i = 0; i < n_glyphs; ++i) {
        const Glyph& g = glyphs_[i];
        if (g.page >= pages || g.size_idx >= n_sizes) {
            logLine("[font] glyph %u out of range (page=%u/%u size_idx=%u/%u)",
                    i, g.page, pages, g.size_idx, n_sizes);
            return false;
        }
        Tex3DS_SubTexture& st = subtex_[i];
        const Tex3DS_SubTexture& b = page_base_[g.page];
        const float W = page_w_[g.page];
        const float H = page_h_[g.page];
        st.width  = g.w;
        st.height = g.h;
        st.left   = b.left + (static_cast<float>(g.x) / W) * (b.right - b.left);
        st.right  = b.left + (static_cast<float>(g.x + g.w) / W) * (b.right - b.left);
        st.top    = b.top + (static_cast<float>(g.y) / H) * (b.bottom - b.top);
        st.bottom = b.top + (static_cast<float>(g.y + g.h) / H) * (b.bottom - b.top);
        lookup_[(static_cast<uint32_t>(g.size_idx) << 21) | g.cp] = i;
    }
    logLine("[font] loaded %u glyphs, %u sizes, %u pages", n_glyphs, n_sizes, pages);
    return true;
}

void FontAtlas::shutdown() {
    for (auto s : sheets_) {
        if (s) C2D_SpriteSheetFree(s);
    }
    sheets_.clear();
    page_tex_.clear();
    page_base_.clear();
    page_w_.clear();
    page_h_.clear();
    subtex_.clear();
    glyphs_.clear();
    sizes_.clear();
    lookup_.clear();
}

int FontAtlas::sizeIndex(int px) const {
    // Prefer regular (non-wide) tiers; wide tiers are only addressed by the
    // explicit 2x lookup in drawInternal(), never via nearest-size search.
    int best = -1;
    int best_d = 1 << 30;
    for (size_t i = 0; i < sizes_.size(); ++i) {
        if (sizes_[i].pad & 1) continue;
        int d = sizes_[i].px > px ? sizes_[i].px - px : px - sizes_[i].px;
        if (d < best_d) { best_d = d; best = static_cast<int>(i); }
    }
    if (best < 0) {
        for (size_t i = 0; i < sizes_.size(); ++i) {
            int d = sizes_[i].px > px ? sizes_[i].px - px : px - sizes_[i].px;
            if (d < best_d) { best_d = d; best = static_cast<int>(i); }
        }
    }
    return best < 0 ? 0 : best;
}

int FontAtlas::pxOf(int size_idx) const {
    if (size_idx < 0 || size_idx >= static_cast<int>(sizes_.size())) return 0;
    return sizes_[size_idx].px;
}

float FontAtlas::lineHeight(int size_idx) const {
    if (size_idx < 0 || size_idx >= static_cast<int>(sizes_.size())) return 0.0f;
    return static_cast<float>(sizes_[size_idx].line_h);
}

const Glyph* FontAtlas::find(int size_idx, uint32_t cp) const {
    auto it = lookup_.find((static_cast<uint32_t>(size_idx) << 21) | cp);
    if (it == lookup_.end()) return nullptr;
    return &glyphs_[it->second];
}

const Glyph* FontAtlas::glyphFor(int size_idx, uint32_t cp) const {
    if (const Glyph* g = find(size_idx, cp)) return g;
    int req = pxOf(size_idx);
    const Glyph* best = nullptr;
    int best_d = 1 << 30;
    for (size_t i = 0; i < sizes_.size(); ++i) {
        if (static_cast<int>(i) == size_idx) continue;
        if (sizes_[i].pad & 1) continue;
        const Glyph* cand = find(static_cast<int>(i), cp);
        if (!cand) continue;
        int d = sizes_[i].px > req ? sizes_[i].px - req : req - sizes_[i].px;
        if (d < best_d) { best_d = d; best = cand; }
    }
    if (best) return best;
    return find(size_idx, '?');
}

namespace {
struct Style {
    bool italic = false, bold = false;
    int px = 0;
    uint32_t rgb = 0;
    bool colored = false;
};

struct Span {
    Style style;
    std::string text;
    std::string tags;
};

std::vector<Span> styled(const std::string& text) {
    std::vector<Span> runs;
    std::vector<std::string> stack;
    for (size_t at = 0; at < text.size();) {
        if (text[at] == '{') {
            auto end = text.find('}', at);
            if (end == std::string::npos) break;
            auto tag = text.substr(at+1, end-at-1);
            if (tag == "reset") stack.clear();
            else if (!tag.empty() && tag[0] == '/') {
                for (size_t i = stack.size(); i-- > 0;)
                    if (stack[i].substr(0,stack[i].find('=')) == tag.substr(1)) {
                        stack.erase(stack.begin()+i);
                        break;
                    }
            } else stack.push_back(tag);
            at = end+1;
            continue;
        }
        Span run;
        Style& st = run.style;
        for (auto& tag : stack) {
            run.tags += "{" + tag + "}";
            if (tag == "i") st.italic = true;
            if (tag == "b") st.bold = true;
            if (tag.find("size=") == 0) st.px = tag[5] == '-' ? 12 : 14;
            if (tag.find("color=#") == 0) {
                auto hex = tag.substr(7);
                if (hex.size() == 3) hex = {hex[0],hex[0],hex[1],hex[1],hex[2],hex[2]};
                auto rgb = std::strtoul(hex.c_str(), nullptr, 16);
                st.colored = true;
                st.rgb = C2D_Color32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 0);
            }
        }
        auto end = text.find('{',at);
        run.text = text.substr(at,end-at);
        runs.push_back(std::move(run));
        at = end;
    }
    return runs;
}
}

float FontAtlas::measure(const std::string& utf8, int size_idx) const {
    if (utf8.find('{') != std::string::npos) {
        float width = 0;
        for (const auto& r : styled(utf8))
            width += measure(r.text, r.style.px ? sizeIndex(r.style.px) : size_idx);
        return width;
    }
    std::vector<uint32_t> cps;
    utf8Decode(utf8, cps);
    float w = 0.0f;
    for (uint32_t cp : cps) {
        const Glyph* g = glyphFor(size_idx, cp);
        if (g) w += static_cast<float>(g->adv64) / 64.0f;
    }
    return w;
}

void FontAtlas::wrap(const std::string& utf8, int size_idx, float max_w, std::vector<std::string>& out) const {
    out.clear();
    if (utf8.find('{') != std::string::npos) {
        // Tags can split a single word across several styled spans.
        const auto runs = styled(utf8);
        struct Letter { uint32_t cp; float width; const Span* run; };
        std::vector<Letter> word;
        float wordWidth = 0, width = 0, gap = 0;
        std::string line;
        const Span* active = nullptr;
        auto flush = [&] {
            out.push_back(line);
            line.clear();
            active = nullptr;
            gap = width = 0;
        };
        auto emit = [&] {
            if (word.empty()) return;
            if (width && width + gap + wordWidth > max_w - 2) flush();
            if (width && gap) {
                line += ' ';
                width += gap;
            }
            for (const auto& c : word) {
                if (width && width + c.width > max_w - 2) flush();
                if (active != c.run) {
                    active = c.run;
                    line += "{reset}" + active->tags;
                }
                utf8Append(line, c.cp);
                width += c.width;
            }
            word.clear();
            gap = wordWidth = 0;
        };
        for (const auto& r : runs) {
            int si = r.style.px ? sizeIndex(r.style.px) : size_idx;
            std::vector<uint32_t> cps;
            utf8Decode(r.text, cps);
            for (auto cp : cps) {
                if (cp == '\n') { emit(); flush(); continue; }
                auto* g = glyphFor(si, cp);
                float w = g ? g->adv64/64.f : 0;
                if (cp == ' ') { emit(); gap = w; continue; }
                if (!word.empty() && (isCJK(cp) || isCJK(word.back().cp) ||
                    isNoLineEndPunct(cp) || isNoLineStartPunct(word.back().cp)) &&
                    !isNoLineStartPunct(cp) && !isNoLineEndPunct(word.back().cp)) emit();
                word.push_back({cp, w, &r});
                wordWidth += w;
            }
        }
        emit();
        if (!line.empty()) out.push_back(line);
        return;
    }
    if (max_w <= 1.0f) {
        out.push_back(utf8);
        return;
    }
    size_t start = 0;
    while (true) {
        size_t nl = utf8.find('\n', start);
        std::string para = utf8.substr(start, (nl == std::string::npos ? utf8.size() : nl) - start);
        std::vector<uint32_t> cps;
        utf8Decode(para, cps);
        bool cjk = false;
        for (auto cp : cps) if (isCJK(cp)) { cjk = true; break; }

        std::string line;
        float line_w = 0.0f;
        size_t i = 0;
        auto flush = [&]() {
            while (!line.empty() && line.back() == ' ') line.pop_back();
            out.push_back(line);
            line.clear();
            line_w = 0.0f;
        };
        auto cpWidth = [&](uint32_t cp) {
            const Glyph* g = glyphFor(size_idx, cp);
            return g ? static_cast<float>(g->adv64) / 64.0f : 0.0f;
        };
        // Remove the final code point of `line` and report it (0 if empty).
        auto popLastCp = [&]() -> uint32_t {
            size_t p = line.size();
            while (p > 0 && (static_cast<unsigned char>(line[p - 1]) & 0xC0) == 0x80) --p;
            if (p == 0) return 0;
            size_t start = p - 1;
            std::vector<uint32_t> tail;
            utf8Decode(line.substr(start), tail);
            if (tail.empty()) return 0;
            uint32_t cp = tail[0];
            line_w -= cpWidth(cp);
            if (line_w < 0.0f) line_w = 0.0f;
            line.erase(start);
            return cp;
        };
        // Break before `next_cp`, honouring kinsoku rules.
        auto breakBefore = [&](uint32_t next_cp) {
            if (isNoLineStartPunct(next_cp)) return; // hang on the current line
            std::vector<uint32_t> lcps;
            utf8Decode(line, lcps);
            if (lcps.size() >= 2 && isNoLineEndPunct(lcps.back())) {
                uint32_t moved = popLastCp();
                flush();
                if (moved) {
                    utf8Append(line, moved);
                    line_w += cpWidth(moved);
                }
            } else {
                flush();
            }
        };

        while (i < cps.size()) {
            size_t j = i;
            bool is_space = (cps[i] == ' ');
            if (is_space) {
                while (j < cps.size() && cps[j] == ' ') ++j;
            } else if (!cjk && cps[i] != 0x2026 && cps[i] != 0x2014) {
                // Keep English quotes, apostrophes and terminal punctuation with the word.
                while (j < cps.size() && cps[j] != ' ') ++j;
            } else if (cps[i] == 0x2026 || cps[i] == 0x2014) {
                j = i+1;
                if (j < cps.size() && cps[j] == cps[i]) ++j;
            } else {
                while (j < cps.size() && isNoLineEndPunct(cps[j])) ++j;
                if (j < cps.size()) {
                    if (isCJK(cps[j]) || isNoLineStartPunct(cps[j])) ++j;
                    else while (j < cps.size() && cps[j] != ' ' && !isCJK(cps[j]) &&
                                !isNoLineEndPunct(cps[j]) &&
                                (!isNoLineStartPunct(cps[j]) || cps[j] == 0x2019)) ++j;
                }
                while (j < cps.size() && isNoLineStartPunct(cps[j])) {
                    if (j+2 < cps.size() && (cps[j]==0x2026 || cps[j]==0x2014) &&
                        cps[j]==cps[j+1] && cps[j]==cps[j+2]) break;
                    ++j;
                }
                // Keep the final two ideographs together if the last would stand alone.
                if (j+1 == cps.size() && isCJK(cps[i]) && isCJK(cps[j]) &&
                    !isNoLineStartPunct(cps[j-1]) && max_w > 4*cpWidth(cps[j])) ++j;
            }
            float tw = 0.0f;
            for (size_t k = i; k < j; ++k) tw += cpWidth(cps[k]);

            if (is_space) {
                if (line_w > 0.0f) {
                    for (size_t k = i; k < j; ++k) utf8Append(line, cps[k]);
                    line_w += tw;
                }
                i = j;
                continue;
            }
            if (line_w > 0.0f && line_w + tw > max_w) {
                if (!cjk || cps[i] == 0x2026 || cps[i] == 0x2014) flush();
                else breakBefore(cps[i]);
            }
            if (tw > max_w) {
                // very long token: break per character
                for (size_t k = i; k < j; ++k) {
                    float cw = cpWidth(cps[k]);
                    if (line_w > 0.0f && line_w + cw > max_w) breakBefore(cps[k]);
                    utf8Append(line, cps[k]);
                    line_w += cw;
                }
            } else {
                for (size_t k = i; k < j; ++k) utf8Append(line, cps[k]);
                line_w += tw;
            }
            i = j;
        }
        flush();
        if (out.empty()) out.push_back("");
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
}

void FontAtlas::drawInternal(float x, float y, int size_idx, const std::string& utf8, uint32_t color, float depth, bool italic) {
    if (!ok()) return;
    // Integer pixel alignment: snap to whole pixels to kill sub-pixel blur.
    x = roundf(x);
    y = roundf(y);
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, color, 1.0f);

    // Wide (800x240) mode: citro2d's logical projection is still 400x240, so
    // one logical X unit equals two physical X pixels. The true 2:1 wide tier
    // (px = 2*req, flag bit0) is baked with full 2x horizontal detail and 1x
    // vertical height, so it must be blitted at scale_x = 0.5 in logical space
    // (= 1:1 physical pixels) and scale_y = 1.0. Without a wide tier we fall
    // back to the 1x glyph at scale 1:1 in logical space (never a 2x stretch).
    int   draw_idx = size_idx;
    float scale_x  = 1.0f;
    float scale_y  = 1.0f;
    bool  wide2x   = false;
    if (wide_mode_) {
        int req = pxOf(size_idx);
        int two = -1;
        for (size_t i = 0; i < sizes_.size(); ++i) {
            if ((sizes_[i].pad & 1) && sizes_[i].px == req * 2) {
                two = static_cast<int>(i);
                break;
            }
        }
        if (two >= 0) {
            draw_idx = two;
            scale_x  = 0.5f;
            scale_y  = 1.0f;
            wide2x   = true;
        } else {
            draw_idx = size_idx;
            scale_x  = 1.0f;
            scale_y  = 1.0f;
        }
    }

    std::vector<uint32_t> cps;
    utf8Decode(utf8, cps);
    float pen = x;  // logical pen in the 400-space (unchanged for measure/wrap)
    for (uint32_t cp : cps) {
        const Glyph* g = glyphFor(size_idx, cp);  // logical metrics drive the advance
        if (!g) continue;
        const Glyph* gd = g;
        bool use_wide = false;
        if (wide2x) {
            if (const Glyph* wg = find(draw_idx, cp)) {
                gd = wg;
                use_wide = true;
            }
        }
        if (gd && gd->w > 0 && gd->h > 0) {
            C2D_Image img;
            img.tex = page_tex_[gd->page];
            img.subtex = &subtex_[gd - glyphs_.data()];
            // Integer pixel alignment for pen as well: snap once per glyph so
            // every blit lands on a whole physical pixel.
            float pen_i = roundf(pen);
            float dx, dy;
            float sx_g, sy_g;
            if (use_wide) {
                // xoff is baked in physical 2x pixels; convert it to logical
                // half-units, then snap the final logical X to the logical 0.5
                // grid so the glyph always starts on a whole physical pixel.
                dx = floorf((pen_i + static_cast<float>(gd->xoff) * 0.5f) * 2.0f + 0.5f) * 0.5f;
                dy = y + static_cast<float>(gd->yoff);
                sx_g = scale_x;
                sy_g = scale_y;
            } else {
                // 1x tier (normal mode or wide fallback): pure logical placement.
                dx = pen_i + static_cast<float>(gd->xoff);
                dy = y + static_cast<float>(gd->yoff);
                sx_g = 1.0f;
                sy_g = 1.0f;
            }
            if (italic && gd->h >= 4) {
                // Two horizontal strips keep the baseline fixed on a 12px face.
                auto top = *img.subtex, bottom = top;
                top.height /= 2;
                bottom.height -= top.height;
                top.bottom = bottom.top = top.top + (top.bottom-top.top) * top.height / gd->h;
                C2D_DrawImageAt({img.tex, &top}, dx+1, roundf(dy), depth, &tint, sx_g, sy_g);
                C2D_DrawImageAt({img.tex, &bottom}, dx, roundf(dy)+top.height, depth, &tint, sx_g, sy_g);
            } else C2D_DrawImageAt(img, dx, roundf(dy), depth, &tint, sx_g, sy_g);
        }
        pen += static_cast<float>(g->adv64) / 64.0f;
    }
}

void FontAtlas::draw(float x, float y, int size_idx, const std::string& utf8, uint32_t color, float depth, bool shadow) {
    if (utf8.empty()) return;
    if (utf8.find('{') != std::string::npos) {
        for (const auto& r : styled(utf8)) {
            const auto& st = r.style;
            int si = st.px ? sizeIndex(st.px) : size_idx;
            uint32_t ink = st.colored ? (color & 0xff000000) | st.rgb : color;
            if (shadow) drawInternal(x+1, y+1, si, r.text, C2D_Color32(0, 0, 0, uint8_t((color >> 24) * .8f)), depth-.002f, st.italic);
            drawInternal(x, y, si, r.text, ink, depth, st.italic);
            if (st.bold) drawInternal(x+1, y, si, r.text, ink, depth, st.italic);
            x += measure(r.text, si);
        }
        return;
    }
    if (shadow) {
        uint32_t a = (color >> 24) & 0xFF;
        uint32_t sh = C2D_Color32(0, 0, 0, static_cast<uint8_t>(a * 0.8f));
        drawInternal(x + 1.0f, y + 1.0f, size_idx, utf8, sh, depth - 0.002f);
    }
    drawInternal(x, y, size_idx, utf8, color, depth);
}

void FontAtlas::drawCentered(float cx, float y, int size_idx, const std::string& utf8, uint32_t color, float depth, bool shadow) {
    draw(cx - measure(utf8, size_idx) * 0.5f, y, size_idx, utf8, color, depth, shadow);
}

void FontAtlas::drawRight(float rx, float y, int size_idx, const std::string& utf8, uint32_t color, float depth, bool shadow) {
    draw(rx - measure(utf8, size_idx), y, size_idx, utf8, color, depth, shadow);
}

} // namespace zato
