#pragma once
#include <citro2d.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace zato {

struct Glyph {
    uint32_t cp;
    uint8_t  size_idx;
    uint8_t  page;
    uint16_t x, y, w, h;   // atlas pixel rect (w=h=0: no ink)
    uint16_t adv64;        // advance in 1/64 px
    int8_t   xoff, yoff;   // cell top-left relative to (pen_x, line_top)
};

struct FontSize {
    uint8_t px;
    uint8_t line_h;
    uint8_t baseline;
    uint8_t pad;   // bit0: "wide" tier (true 2:1 physical glyph; drawn 1:1)
};

// Bitmap font atlas baked by tools/font_baker.py.
// Glyphs are alpha-only; the draw colour comes from a solid C2D tint.
class FontAtlas {
public:
    bool load(const char* bin_path, const char* atlas_fmt);
    void shutdown();
    bool ok() const { return !glyphs_.empty() && !sheets_.empty(); }
    size_t atlasBytes() const {
        size_t bytes = 0;
        for (const auto* t : page_tex_) bytes += size_t(t->width) * t->height; // A8
        return bytes;
    }
    int  pageCount() const { return static_cast<int>(sheets_.size()); }

    int   sizeIndex(int px) const;          // exact size, else nearest
    int   pxOf(int size_idx) const;
    float lineHeight(int size_idx) const;

    float measure(const std::string& utf8, int size_idx) const;
    void  wrap(const std::string& utf8, int size_idx, float max_w, std::vector<std::string>& out) const;

    void draw(float x, float y, int size_idx, const std::string& utf8, uint32_t color,
              float depth, bool shadow = false);
    void drawCentered(float cx, float y, int size_idx, const std::string& utf8, uint32_t color,
                      float depth, bool shadow = false);
    void drawRight(float rx, float y, int size_idx, const std::string& utf8, uint32_t color,
                   float depth, bool shadow = false);

    // 800x240 wide mode: logical 400-space coords map to 800 physical px.
    // Wide tiers (px = 2*base, flag bit0 in the size table) are baked as true
    // 2:1 physical bitmaps and blitted with scale 1:1 — never vertically
    // compressed (no scale_y = 0.5).
    void setWideMode(bool wide) { wide_mode_ = wide; }

private:
    const Glyph* find(int size_idx, uint32_t cp) const;
    const Glyph* glyphFor(int size_idx, uint32_t cp) const;
    void drawInternal(float x, float y, int size_idx, const std::string& utf8, uint32_t color, float depth, bool italic = false);

    std::vector<Glyph>             glyphs_;
    std::vector<FontSize>          sizes_;
    std::unordered_map<uint32_t, uint32_t> lookup_;
    std::vector<C2D_SpriteSheet>   sheets_;
    std::vector<C3D_Tex*>          page_tex_;
    std::vector<Tex3DS_SubTexture> page_base_;
    std::vector<float>             page_w_, page_h_;
    std::vector<Tex3DS_SubTexture> subtex_;
    bool wide_mode_ = false;
};

} // namespace zato
