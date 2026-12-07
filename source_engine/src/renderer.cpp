#include "renderer.h"
#include "ui_strings.h"
#include "util.h"
#include "video_player.h"
#include <3ds.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace zato {

namespace {

constexpr float kTopW = 400.0f;
constexpr float kTopH = 240.0f;
constexpr float kBotW = 320.0f;
constexpr float kBotH = 240.0f;

constexpr uint32_t COL_WHITE   = C2D_Color32(246, 246, 250, 255);
constexpr uint32_t COL_MUTED   = C2D_Color32(150, 160, 178, 255);
constexpr uint32_t COL_SPEAKER = C2D_Color32(240, 120, 120, 255);
constexpr uint32_t COL_ZH      = C2D_Color32(206, 226, 248, 255);
constexpr uint32_t COL_ACCENT  = C2D_Color32(196, 62, 62, 255);
constexpr uint32_t COL_PANEL   = C2D_Color32(8, 10, 16, 232);
constexpr uint32_t COL_BTN     = C2D_Color32(14, 17, 26, 228);
constexpr uint32_t COL_BTN_ON  = C2D_Color32(120, 26, 32, 235);

inline uint32_t withAlpha(uint32_t c, float a) {
    uint32_t base = (c >> 24) & 0xFF;
    uint32_t out = static_cast<uint32_t>(base * std::clamp(a, 0.0f, 1.0f));
    return (c & 0x00FFFFFF) | (out << 24);
}

inline float smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

// ---------------------------------------------------------------------------
// UTF-8 helpers (S2-T02b typewriter reveal)
// ---------------------------------------------------------------------------
size_t utf8CharCount(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

std::string utf8Prefix(const std::string& s, size_t max_chars) {
    if (max_chars == 0 || s.empty()) return std::string();
    size_t n = 0, i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if      ((c & 0xF8) == 0xF0) len = 4;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xE0) == 0xC0) len = 2;
        if (i + len > s.size()) break; // truncated tail byte sequence
        if (n == max_chars) break;
        ++n;
        i += len;
    }
    return s.substr(0, i);
}

namespace {
// Typewriter reveal: EN and ZH carry independent character cursors so a long
// translation can never cut the other language short. Once reveal_done (or
// fast_skip) is set both strings are shown in full.
void revealTruncate(const RenderState& st, std::string& en, std::string& zh) {
    en = st.text_en;
    zh = st.text_zh;
    if (st.reveal_done || st.fast_skip) return;
    const size_t en_n = static_cast<size_t>(std::max(0.0f, st.reveal_en_chars));
    const size_t zh_n = static_cast<size_t>(std::max(0.0f, st.reveal_zh_chars));
    en = utf8Prefix(st.text_en, en_n);
    zh = utf8Prefix(st.text_zh, zh_n);
}
} // namespace

// ---------------------------------------------------------------------------
// init / shutdown
// ---------------------------------------------------------------------------
bool Renderer::init(const UiText* ui) {
    ui_ = ui;
    gfxInitDefault();
    // Old 2DS is single-screen without a parallax barrier: the 800x240 wide
    // framebuffer cannot be presented there, so hard-disable wide/3D.
    u8 sys_model = 0;
    if (R_SUCCEEDED(cfguInit())) { CFGU_GetSystemModel(&sys_model); cfguExit(); }
    can_wide_ = (sys_model != CFG_MODEL_2DS);
    // Decide the initial stereoscopic / wide mode once, up front, so the very
    // first presented frame already matches the physical 3D slider position.
    float slider = osGet3DSliderState();
    bool want_3d = (slider > 0.08f);
    is_3d_ = want_3d;
    wide_mode_ = !want_3d;
    if (!can_wide_) { is_3d_ = false; wide_mode_ = false; }
    mode_debounce_ = 0;
    // gfxSet3D() / gfxSetWide() both write the same gfxTopMode byte: never call
    // both or the second overwrites the first (MODE_3D -> MODE_2D).
    if (is_3d_)          gfxSet3D(true);
    else if (wide_mode_) gfxSetWide(true);
    else                 gfxSet3D(false);

    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();

    recreateTargets();

    font_.load("romfs:/font/font.bin", "romfs:/font/atlas_%d.t3x");

    // Two full pure-black presented frames right after the targets exist:
    // flushes every double-buffered framebuffer so boot never shows stale
    // top/bottom overlap garbage (T06a).
    clearBootBuffers();

    // Persistent Steam-original GUI sheets; each slot is null-safe and every
    // draw site falls back to the old solid-rectangle look when missing.
    // All 8 core sheets warm-load here up front: no first-frame disk hitch.
    loadUiTextures();

    // Snow particle groups mirror the original SnowBlossom parameters
    // (speeds scaled from 1280x720 to 400x240).
    struct GroupDef { int n; float vx0, vx1, vy0, vy1; const char* tex; float s0, s1; bool streak; };
    static const GroupDef defs[7] = {
        {70,  7, 10,   7,  10,  "snow1",     5, 9, false},  // snow1
        {30,  3,  7,  13,  20,  "snow2",     4, 7, false},  // snow2
        {100, 0,  0, -500, -333, "redsnow1", 4, 7, true},   // snowred1
        {100, 0,  0, -667, -333, "redsnow2", 4, 7, true},   // snowred2
        {70,  7, 10, -10,  -7,  "snow1",     5, 9, false},  // snowup1
        {30,  3,  7, -20, -13,  "snow2",     4, 7, false},  // snowup2
        {70,  3,  7, -10,  -7,  "snowpink1", 5, 9, false},  // snowup3
    };
    srand(12345);
    for (int g = 0; g < 7; ++g) {
        SnowGroup& grp = groups_[g];
        grp.count = defs[g].n;
        grp.vxmin = defs[g].vx0; grp.vxmax = defs[g].vx1;
        grp.vymin = defs[g].vy0; grp.vymax = defs[g].vy1;
        grp.tex = defs[g].tex;
        grp.smin = defs[g].s0; grp.smax = defs[g].s1;
        grp.streak = defs[g].streak;
        grp.parts.resize(grp.count);
        for (auto& p : grp.parts) {
            p.x = static_cast<float>(rand() % 400);
            p.y = static_cast<float>(rand() % 240);
            p.vx = grp.vxmin + (grp.vxmax - grp.vxmin) * (static_cast<float>(rand() % 1000) / 999.0f);
            p.vy = grp.vymin + (grp.vymax - grp.vymin) * (static_cast<float>(rand() % 1000) / 999.0f);
            p.size = grp.smin + (grp.smax - grp.smin) * (static_cast<float>(rand() % 1000) / 999.0f);
            p.alpha = 0.45f + 0.55f * (static_cast<float>(rand() % 1000) / 999.0f);
            p.depth = static_cast<uint8_t>(rand() % 3);
        }
    }

    worker_stop_ = false;
    worker_ = std::thread(&Renderer::workerLoop, this);
    return true;
}

void Renderer::shutdown() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        worker_stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    for (auto& d : done_queue_) free(d.data);
    done_queue_.clear();

    for (auto& kv : cache_) {
        if (kv.second.sheet) C2D_SpriteSheetFree(kv.second.sheet);
    }
    cache_.clear();
    for (auto& kv : thumb_cache_) {
        if (kv.second.sheet) C2D_SpriteSheetFree(kv.second.sheet);
    }
    thumb_cache_.clear();
    freeUiTextures();
    font_.shutdown();
    if (top_left_) C3D_RenderTargetDelete(top_left_);
    if (top_right_) C3D_RenderTargetDelete(top_right_);
    if (bottom_) C3D_RenderTargetDelete(bottom_);
    top_left_ = top_right_ = bottom_ = nullptr;
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

void Renderer::recreateTargets() {
    C3D_FrameSync();
    if (top_left_) { C3D_RenderTargetDelete(top_left_); top_left_ = nullptr; }
    if (top_right_) { C3D_RenderTargetDelete(top_right_); top_right_ = nullptr; }
    if (bottom_) { C3D_RenderTargetDelete(bottom_); bottom_ = nullptr; }
    top_left_ = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    if (is_3d_) top_right_ = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
    bottom_ = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
}

void Renderer::clearBootBuffers() {
    // Each C3D target is double-buffered, so a single clear leaves one stale
    // buffer that later surfaces as an overlap ghost. Two complete
    // begin/end round-trips with a vblank wait between them flush the whole
    // chain to pure black (T06a).
    for (int i = 0; i < 2; ++i) {
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C2D_TargetClear(top_left_, C2D_Color32(0, 0, 0, 255));
        if (top_right_) C2D_TargetClear(top_right_, C2D_Color32(0, 0, 0, 255));
        if (bottom_) C2D_TargetClear(bottom_, C2D_Color32(0, 0, 0, 255));
        C3D_FrameEnd(0);
        gspWaitForVBlank();
    }
}

void Renderer::setWideMode(bool wide) {
    if (!can_wide_) wide = false;
    wide_mode_ = wide;
    is_3d_ = can_wide_ && !wide;
    // Mutually exclusive: one gfxTopMode write only (0=2D, 1=3D, 2=WIDE).
    if (is_3d_)          gfxSet3D(true);
    else if (wide_mode_) gfxSetWide(true);
    else                 gfxSet3D(false);
    recreateTargets();
    // Kill residue stacking across the wide/3D rebuild (T06a).
    clearBootBuffers();
}

void Renderer::setManifests(std::vector<std::string> tex, std::vector<std::string> thumb) {
    tex_manifest_ = std::move(tex);
    thumb_manifest_ = std::move(thumb);
}

void Renderer::setNamedTexture(const std::string& name, uint32_t id) { named_[name] = id; }

void Renderer::setLineTables(const StringTable* en, const StringTable* zh) {
    lines_en_ = en;
    lines_zh_ = zh;
}

uint32_t Renderer::namedTexture(const std::string& name) const {
    auto it = named_.find(name);
    return it == named_.end() ? kNoTex : it->second;
}

// ---------------------------------------------------------------------------
// texture cache + async preload worker
// ---------------------------------------------------------------------------
void Renderer::workerLoop() {
    while (true) {
        uint32_t id = 0;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [this] { return worker_stop_ || !req_queue_.empty(); });
            if (worker_stop_) return;
            id = req_queue_.front();
            req_queue_.pop_front();
        }
        if (id >= tex_manifest_.size()) continue;
        FILE* f = fopen(tex_manifest_[id].c_str(), "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > (4 << 20)) { fclose(f); continue; }
        uint8_t* buf = static_cast<uint8_t*>(malloc(static_cast<size_t>(sz)));
        if (!buf) { fclose(f); continue; }
        size_t got = fread(buf, 1, static_cast<size_t>(sz), f);
        fclose(f);
        if (got != static_cast<size_t>(sz)) { free(buf); continue; }
        std::lock_guard<std::mutex> lk(mtx_);
        done_queue_.push_back({id, buf, static_cast<size_t>(sz)});
    }
}

void Renderer::preloadTextureAsync(uint32_t tex_id) {
    if (tex_id == kNoTex || tex_id >= tex_manifest_.size()) return;
    if (cache_.count(tex_id)) return;
    std::lock_guard<std::mutex> lk(mtx_);
    for (uint32_t p : pending_) {
        if (p == tex_id) return;
    }
    if (req_queue_.size() >= 8 || done_queue_.size() >= 8) return;
    pending_.push_back(tex_id);
    req_queue_.push_back(tex_id);
    cv_.notify_one();
}

void Renderer::pumpPreload() {
    for (int i = 0; i < 2; ++i) {
        DoneItem item{};
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (done_queue_.empty()) return;
            item = done_queue_.front();
            done_queue_.pop_front();
            pending_.erase(std::remove(pending_.begin(), pending_.end(), item.id), pending_.end());
        }
        if (cache_.count(item.id)) { free(item.data); continue; }
        C2D_SpriteSheet sheet = C2D_SpriteSheetLoadFromMem(item.data, item.size);
        free(item.data);
        if (sheet) {
            CacheEntry e;
            e.sheet = sheet;
            e.last_use = ++use_counter_;
            cache_[item.id] = e;
        }
    }
}

C2D_SpriteSheet Renderer::getOrLoadTexture(uint32_t tex_id) {
    if (tex_id == kNoTex || tex_id >= tex_manifest_.size()) return nullptr;
    auto it = cache_.find(tex_id);
    if (it != cache_.end()) {
        it->second.last_use = ++use_counter_;
        return it->second.sheet;
    }
    C2D_SpriteSheet sheet = C2D_SpriteSheetLoad(tex_manifest_[tex_id].c_str());
    if (!sheet) return nullptr;
    CacheEntry e;
    e.sheet = sheet;
    e.last_use = ++use_counter_;
    cache_[tex_id] = e;

    // Evict the least recently used entries when the cache grows too large.
    while (cache_.size() > 40) {
        auto oldest = cache_.begin();
        for (auto jt = cache_.begin(); jt != cache_.end(); ++jt) {
            if (jt->second.last_use < oldest->second.last_use) oldest = jt;
        }
        if (oldest->second.sheet) C2D_SpriteSheetFree(oldest->second.sheet);
        cache_.erase(oldest);
    }
    return sheet;
}

C2D_SpriteSheet Renderer::getOrLoadThumb(uint32_t thumb_id) {
    if (thumb_id == kNoTex || thumb_id >= thumb_manifest_.size()) return nullptr;
    auto it = thumb_cache_.find(thumb_id);
    if (it != thumb_cache_.end()) return it->second.sheet;
    C2D_SpriteSheet sheet = C2D_SpriteSheetLoad(thumb_manifest_[thumb_id].c_str());
    if (!sheet) return nullptr;
    CacheEntry e;
    e.sheet = sheet;
    e.last_use = ++use_counter_;
    thumb_cache_[thumb_id] = e;
    if (thumb_cache_.size() > 12) {
        auto oldest = thumb_cache_.begin();
        for (auto jt = thumb_cache_.begin(); jt != thumb_cache_.end(); ++jt) {
            if (jt->second.last_use < oldest->second.last_use) oldest = jt;
        }
        if (oldest->second.sheet) C2D_SpriteSheetFree(oldest->second.sheet);
        thumb_cache_.erase(oldest);
    }
    return sheet;
}

void Renderer::clearUnusedTextures(const std::vector<uint32_t>& keep) {
    if (cache_.size() <= 12) return;
    for (auto it = cache_.begin(); it != cache_.end();) {
        bool k = false;
        for (uint32_t id : keep) {
            if (id == it->first) { k = true; break; }
        }
        if (!k) {
            if (it->second.sheet) C2D_SpriteSheetFree(it->second.sheet);
            it = cache_.erase(it);
        } else {
            ++it;
        }
    }
}

// ---------------------------------------------------------------------------
// particles
// ---------------------------------------------------------------------------
void Renderer::updateParticles(float dt, uint8_t snow_mask) {
    for (int g = 0; g < 7; ++g) {
        SnowGroup& grp = groups_[g];
        grp.active = (snow_mask & (1u << g)) != 0;
        if (!grp.active) continue;
        for (auto& p : grp.parts) {
            p.x += p.vx * dt;
            p.y += p.vy * dt;
            if (p.x < -12.0f) p.x += 424.0f;
            if (p.x > 412.0f) p.x -= 424.0f;
            if (p.y < -24.0f) p.y += 288.0f;
            if (p.y > 264.0f) p.y -= 288.0f;
        }
    }
}

void Renderer::drawSnow(float eye) {
    // Three parallax depths: far (+3.5), mid (+0.5) and in-front (-2.5) of the
    // screen plane, so snow drifts from the background all the way to camera.
    static const float kDepthShift[3] = {3.5f, 0.5f, -2.5f};
    for (int g = 0; g < 7; ++g) {
        const SnowGroup& grp = groups_[g];
        if (!grp.active) continue;
        uint32_t tid = namedTexture(grp.tex);
        C2D_SpriteSheet sheet = getOrLoadTexture(tid);
        if (!sheet) continue;
        C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
        float base = static_cast<float>(img.subtex->width);
        for (const auto& p : grp.parts) {
            C2D_ImageTint tint;
            C2D_AlphaImageTint(&tint, p.alpha);
            float px = p.size / base;
            float py = grp.streak ? px * 3.0f : px;
            // Per-particle 3D parallax depth: 0=far, 1=screen plane, 2=near.
            float shift = eye * kDepthShift[p.depth < 3 ? p.depth : 2];
            C2D_DrawImageAt(img, p.x - p.size * 0.5f + shift,
                            p.y - p.size * 0.5f, 0.60f, &tint, px, py);
        }
    }
}

// ---------------------------------------------------------------------------
// text helpers
// ---------------------------------------------------------------------------
const std::string& Renderer::ui(int idx, LangMode m) const {
    static const std::string kEmpty;
    if (!ui_) return kEmpty;
    return ui_->get(idx, m);
}

TextBlock Renderer::layoutText(const std::string& text, float max_w, int max_lines, const std::vector<int>& px) {
    TextBlock out;
    for (size_t i = 0; i < px.size(); ++i) {
        int si = font_.sizeIndex(px[i]);
        std::vector<std::string> lines;
        font_.wrap(text, si, max_w, lines);
        bool last = (i + 1 == px.size());
        if (static_cast<int>(lines.size()) <= max_lines || last) {
            if (static_cast<int>(lines.size()) > max_lines) lines.resize(max_lines);
            out.lines = lines;
            out.size_idx = si;
            out.line_h = font_.lineHeight(si);
            out.height = out.line_h * static_cast<float>(lines.size());
            return out;
        }
    }
    return out;
}

void Renderer::drawFrame(float x, float y, float w, float h, uint32_t color, float t, float depth) {
    C2D_DrawRectSolid(x, y, depth, w, t, color);
    C2D_DrawRectSolid(x, y + h - t, depth, w, t, color);
    C2D_DrawRectSolid(x, y, depth, t, h, color);
    C2D_DrawRectSolid(x + w - t, y, depth, t, h, color);
}

// ---------------------------------------------------------------------------
// persistent GUI textures (Steam-original art, S2-T02a)
// ---------------------------------------------------------------------------
bool Renderer::loadUiTextures() {
    static const char* paths[GUI_COUNT] = {
        "romfs:/tex/gui_textbox.t3x",
        "romfs:/tex/gui_namebox.t3x",
        "romfs:/tex/gui_main_menu.t3x",
        "romfs:/tex/gui_game_menu.t3x",
        "romfs:/tex/gui_nvl.t3x",
        "romfs:/tex/gui_frame.t3x",
        "romfs:/tex/gui_btn_idle.t3x",
        "romfs:/tex/gui_btn_hover.t3x",
    };
    for (int i = 0; i < GUI_COUNT; ++i) {
        gui_tex_[i] = C2D_SpriteSheetLoad(paths[i]); // stays nullptr on failure
        if (!gui_tex_[i]) printf("[renderer] UI tex missing, fallback rects: %s\n", paths[i]);
    }
    return true;
}

void Renderer::freeUiTextures() {
    for (int i = 0; i < GUI_COUNT; ++i) {
        if (gui_tex_[i]) C2D_SpriteSheetFree(gui_tex_[i]);
        gui_tex_[i] = nullptr;
    }
}

bool Renderer::drawUiTex(int which, float x, float y, float depth, float w, float h, float alpha) {
    if (which < 0 || which >= GUI_COUNT || !gui_tex_[which]) return false;
    C2D_Image img = C2D_SpriteSheetGetImage(gui_tex_[which], 0);
    if (!img.tex || !img.subtex) return false;
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, std::clamp(alpha, 0.0f, 1.0f));
    C2D_DrawImageAt(img, x, y, depth, &tint,
                    w / static_cast<float>(img.subtex->width),
                    h / static_cast<float>(img.subtex->height));
    return true;
}

bool Renderer::drawBtnTex(float x, float y, float w, float h, bool hover, float depth, float alpha) {
    return drawUiTex(hover ? GUI_BTN_HOVER : GUI_BTN_IDLE, x, y, depth, w, h, alpha);
}

// Soft snow overlay for the title screen: animates group-0 particle positions
// from a time seed WITHOUT mutating the live game snow state.
void Renderer::drawTitleSnow(float eye) {
    static const float kDepthShift[3] = {3.5f, 0.5f, -2.5f};
    float t = static_cast<float>(osGetTime() % 1000000ULL) / 1000.0f;
    const SnowGroup& g = groups_[0];
    for (const Particle& p : g.parts) {
        float y = std::fmod(p.y + p.vy * t + 240.0f * 8.0f, 240.0f);
        float x = std::fmod(p.x + p.vx * t + 400.0f * 16.0f, 400.0f);
        if (x < 0.0f) x += 400.0f;
        float tw = 0.65f + 0.35f * std::sin(t * 2.1f + x * 0.35f + y * 0.21f);
        uint8_t a = static_cast<uint8_t>(110.0f * p.alpha * tw + 28.0f);
        float shift = eye * kDepthShift[p.depth < 3 ? p.depth : 2];
        float s = p.size;
        C2D_DrawRectSolid(x + shift, y, 0.42f, s, s, C2D_Color32(255, 255, 255, a));
    }
}

void Renderer::drawButton(float x, float y, float w, float h, const std::string& label, const std::string& sub,
                          bool active, bool enabled, uint32_t action) {
    regions_.push_back({x, y, w, h, action});
    if (drawBtnTex(x, y, w, h, active, 0.30f, enabled ? 1.0f : 0.55f)) {
        // Steam-original button art drawn; no extra border needed.
    } else {
        uint32_t fill = active ? COL_BTN_ON : COL_BTN;
        if (!enabled) fill = C2D_Color32(14, 17, 26, 120);
        C2D_DrawRectSolid(x, y, 0.30f, w, h, fill);
        drawFrame(x, y, w, h, active ? COL_WHITE : C2D_Color32(190, 194, 204, 210), 1.0f, 0.32f);
    }
    int lsi = font_.sizeIndex(sub.empty() ? 14 : 14);
    int ssi = font_.sizeIndex(12);
    uint32_t lc = enabled ? COL_WHITE : COL_MUTED;
    if (sub.empty()) {
        float lh = font_.lineHeight(lsi);
        font_.drawCentered(x + w * 0.5f, y + (h - lh) * 0.5f, lsi, label, lc, 0.35f);
    } else {
        font_.drawCentered(x + w * 0.5f, y + 5.0f, lsi, label, lc, 0.35f);
        font_.drawCentered(x + w * 0.5f, y + h - font_.lineHeight(ssi) - 4.0f, ssi, sub, COL_MUTED, 0.35f);
    }
}

// ---------------------------------------------------------------------------
// top screen
// ---------------------------------------------------------------------------
void Renderer::drawScene(const Scene& sc, float alpha, float x_off, float y_off, float eye) {
    if (alpha <= 0.004f) return;
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, alpha);
    // `eye` carries the signed slider value. Positive shift = deeper into the
    // screen, negative = floating in front of it.
    const float bg_shift = eye * 5.0f;    // background / CG: deep parallax
    float depth = 0.10f;
    int sprite_idx = 0;
    for (const Layer& l : sc.layers) {
        depth += 0.02f;
        if (l.kind == LayerKind::Text) continue; // text overlays are drawn by the caller
        C2D_SpriteSheet sheet = getOrLoadTexture(l.tex);
        if (!sheet) continue;
        C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
        float w = static_cast<float>(img.subtex->width);
        float h = static_cast<float>(img.subtex->height);
        if (l.kind == LayerKind::Full) {
            // +16px horizontal overscan so ±eye never exposes a screen edge.
            C2D_DrawImageAt(img, x_off - 8.0f + bg_shift, y_off, depth, &tint,
                            (kTopW + 16.0f) / w, kTopH / h);
        } else {
            float cx = (l.pos == 1 ? 100.0f : (l.pos == 2 ? 300.0f : 200.0f)) + x_off;
            // Mid-ground character layer: nearer than the 5px background by
            // 4.2px, with 0.4px spacing between successive sprites.
            const float chr_shift = eye * (0.8f - 0.4f * static_cast<float>(sprite_idx));
            ++sprite_idx;
            // Character sprites ease in from alpha 0 over ~0.18s (dt*5.5).
            const int slot = static_cast<int>(l.pos) & 3;
            const float a = alpha * sprite_alpha_[slot];
            if (a <= 0.004f) continue;
            C2D_ImageTint sprite_tint;
            C2D_AlphaImageTint(&sprite_tint, a);
            C2D_DrawImageAt(img, cx + chr_shift - w * 0.5f, kTopH - h + y_off,
                            depth, &sprite_tint, 1.0f, 1.0f);
        }
    }
}

void Renderer::updateSpriteFade(const Scene& sc, float dt) {
    for (const Layer& l : sc.layers) {
        if (l.kind != LayerKind::Sprite || l.tex == kNoTex) continue;
        const int slot = static_cast<int>(l.pos) & 3;
        if (prev_sprite_tex_[slot] != static_cast<uint16_t>(l.tex)) {
            prev_sprite_tex_[slot] = static_cast<uint16_t>(l.tex);
            sprite_alpha_[slot] = 0.0f;
        }
        sprite_alpha_[slot] = std::min(1.0f, sprite_alpha_[slot] + dt * 5.5f);
    }
}

void Renderer::drawGameTop(const RenderState& st, float eye) {
    // Per-frame dt for the sprite fade-in (clamped so a hitch can't jump it).
    uint64_t now = osGetTime();
    float dt = last_fade_tick_ ? std::min(0.10f, static_cast<float>(now - last_fade_tick_) / 1000.0f)
                               : 0.016f;
    last_fade_tick_ = now;
    updateSpriteFade(st.cur, dt);

    float t = (st.trans_dur > 0.0f) ? std::clamp(st.trans_t / st.trans_dur, 0.0f, 1.0f) : 1.0f;
    float e = smooth(t);
    switch (st.trans) {
        case TransType::None:
            drawScene(st.cur, 1.0f, 0.0f, 0.0f, eye);
            break;
        case TransType::Dissolve:
            drawScene(st.prev, 1.0f, 0.0f, 0.0f, eye);
            drawScene(st.cur, e, 0.0f, 0.0f, eye);
            break;
        case TransType::Fade: {
            bool first = (t < 0.5f);
            drawScene(first ? st.prev : st.cur, 1.0f, 0.0f, 0.0f, eye);
            float k = 1.0f - std::fabs(2.0f * t - 1.0f);
            C2D_DrawRectSolid(0, 0, 0.65f, kTopW, kTopH, C2D_Color32(0, 0, 0, static_cast<uint8_t>(255 * k)));
            break;
        }
        case TransType::Hold:
            drawScene(t < 1.0f ? st.prev : st.cur, 1.0f, 0.0f, 0.0f, eye);
            break;
        case TransType::Punch: {
            // Damped high-frequency shake: hpunch slides horizontally,
            // vpunch (default) slides vertically (S2-T02b).
            float p = std::clamp(t, 0.0f, 1.0f);
            float off = std::sinf(p * 42.0f) * (1.0f - p) * 7.0f;
            if (st.trans_h) drawScene(st.cur, 1.0f, off, 0.0f, eye);
            else            drawScene(st.cur, 1.0f, 0.0f, off, eye);
            break;
        }
        case TransType::SlideInRight:
            drawScene(st.prev, 1.0f, 0.0f, 0.0f, eye);
            drawScene(st.cur, 1.0f, (1.0f - e) * kTopW, 0.0f, eye);
            break;
        case TransType::SlideInLeft:
            drawScene(st.prev, 1.0f, 0.0f, 0.0f, eye);
            drawScene(st.cur, 1.0f, -(1.0f - e) * kTopW, 0.0f, eye);
            break;
        case TransType::SlideOutLeft:
            drawScene(st.cur, 1.0f, 0.0f, 0.0f, eye);
            drawScene(st.prev, 1.0f, -e * kTopW, 0.0f, eye);
            break;
        case TransType::SlideOutRight:
            drawScene(st.cur, 1.0f, 0.0f, 0.0f, eye);
            drawScene(st.prev, 1.0f, e * kTopW, 0.0f, eye);
            break;
        case TransType::PushLeft:
            drawScene(st.prev, 1.0f, -e * kTopW, 0.0f, eye);
            drawScene(st.cur, 1.0f, (1.0f - e) * kTopW, 0.0f, eye);
            break;
    }

    // `show text "..."` overlays ride on top of the scene on the foreground
    // parallax layer, together with the dialog box.
    const float fg = -eye * 2.0f;
    for (const Layer& l : st.cur.layers) {
        if (l.kind != LayerKind::Text || l.str == kNoTex) continue;
        const StringTable* tbl = (st.lang_mode == LangMode::ZH_ONLY) ? lines_zh_ : lines_en_;
        if (!tbl) continue;
        const std::string& s = tbl->get(l.str);
        if (s.empty()) continue;
        static const std::vector<int> px = {14, 12};
        TextBlock tb = layoutText(s, kTopW - 20.0f, 12, px);
        float y = 10.0f;
        for (const auto& line : tb.lines) {
            font_.draw(10.0f + fg, y, tb.size_idx, line, COL_WHITE, 0.68f, true);
            y += tb.line_h;
        }
        if (st.lang_mode == LangMode::BILINGUAL && lines_zh_) {
            const std::string& z = lines_zh_->get(l.str);
            if (z != s) {
                TextBlock zb = layoutText(z, kTopW - 20.0f, 12, px);
                for (const auto& line : zb.lines) {
                    font_.draw(10.0f + fg, y, zb.size_idx, line, COL_ZH, 0.68f, true);
                    y += zb.line_h;
                }
            }
        }
    }

    drawSnow(eye);
    drawDate(st, eye);

    if (!st.hide_ui && st.subtitle_dock == SubtitleDock::TOP_SCREEN) {
        if (st.nvl_visible) drawNvl(st, eye);
        else drawTextBox(st, eye);
    }
    drawToast(st, eye);
}

void Renderer::drawDate(const RenderState& st, float eye) {
    if (!st.date_visible || st.date_str == kNoTex) return;
    const StringTable* tbl = (st.lang_mode == LangMode::ZH_ONLY) ? lines_zh_ : lines_en_;
    if (!tbl) return;
    int si = font_.sizeIndex(12);
    const float fg = -eye * 2.0f;
    font_.draw(14.0f + fg, 10.0f, si, tbl->get(st.date_str), COL_WHITE, 0.70f, true);
}

void Renderer::drawToast(const RenderState& st, float eye) {
    if (st.toast_timer <= 0.0f || st.toast_msg.empty()) return;
    int si = font_.sizeIndex(12);
    const float fg = -eye * 2.0f;
    float w = font_.measure(st.toast_msg, si) + 14.0f;
    float x = kTopW - w - 8.0f + fg;
    C2D_DrawRectSolid(x, 8.0f, 0.90f, w, 20.0f, C2D_Color32(0, 0, 0, 220));
    drawFrame(x, 8.0f, w, 20.0f, COL_ACCENT, 1.0f, 0.91f);
    font_.draw(x + 7.0f, 11.0f, si, st.toast_msg, COL_WHITE, 0.92f);
}

void Renderer::drawTextBox(const RenderState& st, float eye) {
    float alpha = st.window_alpha;
    if (alpha <= 0.01f) return;
    // All top-screen geometry stays in the shared 400x240 logical space, also
    // in 800x240 Wide mode (citro2d's projection is 400x240 there too).
    const float fg = -eye * 2.0f; // foreground: floats in front of the screen
    const bool peek_active = (st.peek_zh_held || st.peek_zh_toggled);
    bool show_en = (st.lang_mode != LangMode::ZH_ONLY);
    bool show_zh = (st.lang_mode != LangMode::EN_ONLY) || peek_active;
    // Full-width Steam-original dialog geometry (T06a): 6px side margins,
    // 14px safe text padding, 360px max line width.
    const float box_x = 6.0f, box_w = 388.0f;
    const float pad_x = 14.0f;
    const float text_x = box_x + pad_x;          // 20.0f
    const float text_w = box_w - 2.0f * pad_x;   // 360.0f
    static const std::vector<int> en_px = {16, 14, 12};
    static const std::vector<int> zh_px = {14, 12};
    // Larger capacities stop long `extend` paragraphs from being cut off:
    // bilingual EN=4/ZH=3, single-language 5 lines each.
    int en_max = (show_en && show_zh) ? 4 : 5;
    int zh_max = (show_en && show_zh) ? 3 : 5;
    TextBlock en, zh;
    std::string en_text, zh_text;
    revealTruncate(st, en_text, zh_text);
    if (show_en) en = layoutText(en_text, text_w, en_max, en_px);
    if (show_zh) zh = layoutText(zh_text, text_w, zh_max, zh_px);
    float total = en.height + zh.height + ((en.height > 0.0f && zh.height > 0.0f) ? 3.0f : 0.0f);
    float box_h = std::clamp(total + 18.0f, 74.0f, 132.0f);
    float box_y = floorf(kTopH - box_h - 3.0f);

    // Quiet dark underlay first: keeps bright backgrounds from bleeding
    // through the (partly translucent) Steam textbox art (T06a).
    C2D_DrawRectSolid(box_x + fg, box_y, 0.79f, box_w, box_h,
                      withAlpha(C2D_Color32(10, 12, 18, 165), alpha));
    // Full-width Steam-original textbox (392x84 full-bleed art, T03 crop);
    // falls back to the translucent rect + hairline frame when missing.
    if (!drawUiTex(GUI_TEXTBOX, box_x + fg, box_y, 0.80f, box_w, box_h, alpha)) {
        C2D_DrawRectSolid(box_x + fg, box_y, 0.80f, box_w, box_h,
                          withAlpha(C2D_Color32(0, 0, 0, 238), alpha));
    }
    // 1px hairline frame for a crisp finish.
    drawFrame(box_x + fg, box_y, box_w, box_h,
              withAlpha(C2D_Color32(255, 255, 255, 210), alpha), 1.0f, 0.82f);

    const std::string& spk = (st.lang_mode == LangMode::ZH_ONLY) ? st.speaker_zh : st.speaker_en;
    if (!spk.empty()) {
        // Namebox hugs the dialog's top-left corner (T06a).
        int nsi = font_.sizeIndex(14);
        float name_w = font_.measure(spk, nsi);
        float nh = 20.0f;
        float nx = box_x + 8.0f;
        float nw = std::clamp(name_w + 20.0f, 64.0f, 180.0f);
        float ny = floorf(box_y - nh + 2.0f);
        if (!drawUiTex(GUI_NAMEBOX, nx + fg, ny, 0.80f, nw, nh, alpha)) {
            C2D_DrawRectSolid(nx + fg, ny, 0.80f, nw, nh,
                              withAlpha(C2D_Color32(0, 0, 0, 238), alpha));
            drawFrame(nx + fg, ny, nw, nh,
                      withAlpha(C2D_Color32(255, 255, 255, 225), alpha), 1.0f, 0.82f);
        }
        font_.drawCentered(nx + nw * 0.5f + fg, floorf(ny + 2.0f), nsi, spk,
                           withAlpha(COL_SPEAKER, alpha), 0.85f);
    }

    const float pad_y = floorf(std::max(8.0f, (box_h - total) * 0.5f));
    float y = box_y + pad_y;
    for (const auto& line : en.lines) {
        if (st.text_centered) font_.drawCentered(kTopW * 0.5f + fg, y, en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.85f, true);
        else font_.draw(text_x + fg, y, en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.85f, true);
        y += en.line_h;
    }
    if (en.height > 0.0f && zh.height > 0.0f) y += 3.0f;
    for (const auto& line : zh.lines) {
        if (st.text_centered) font_.drawCentered(kTopW * 0.5f + fg, y, zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.85f, true);
        else font_.draw(text_x + fg, y, zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.85f, true);
        y += zh.line_h;
    }

    // "press A" indicator
    if (st.waiting) {
        int si = font_.sizeIndex(12);
        font_.drawRight(kTopW - 12.0f + fg, box_y + box_h - font_.lineHeight(si) - 8.0f, si,
                        ui(UI_PRESS_A, st.lang_mode), withAlpha(COL_MUTED, alpha), 0.86f);
    }
}

void Renderer::drawNvl(const RenderState& st, float eye) {
    float alpha = st.nvl_alpha;
    if (alpha <= 0.01f) return;
    const float fg = -eye * 2.0f; // foreground: floats in front of the screen
    // Steam-original NVL backdrop: full-bleed with ±8px overscan so the
    // foreground parallax shift can never expose a side edge.
    if (!drawUiTex(GUI_NVL, -8.0f + fg, 0, 0.70f, kTopW + 16.0f, kTopH, alpha))
        C2D_DrawRectSolid(-8.0f + fg, 0, 0.70f, kTopW + 16.0f, kTopH, withAlpha(C2D_Color32(0, 0, 0, 208), alpha));
    const float name_w = 84.0f;
    const float text_x = name_w + 12.0f;
    const float text_w = kTopW - text_x - 14.0f;
    static const std::vector<int> en_px = {16, 14, 12};
    static const std::vector<int> zh_px = {14, 12};
    bool show_en = (st.lang_mode != LangMode::ZH_ONLY);
    bool show_zh = (st.lang_mode != LangMode::EN_ONLY) || st.peek_zh_held || st.peek_zh_toggled;

    float y = kTopH - 12.0f;
    for (int i = static_cast<int>(st.nvl_lines.size()) - 1; i >= 0; --i) {
        const NvlLine& ln = st.nvl_lines[i];
        TextBlock en, zh;
        if (show_en) en = layoutText(ln.text_en, text_w, 4, en_px);
        if (show_zh) zh = layoutText(ln.text_zh, text_w, 4, zh_px);
        float h = en.height + zh.height + ((en.height > 0.0f && zh.height > 0.0f) ? 2.0f : 0.0f);
        y -= h;
        if (y < 8.0f) break;
        const std::string& spk = (st.lang_mode == LangMode::ZH_ONLY) ? ln.speaker_zh : ln.speaker_en;
        if (!spk.empty()) {
            int nsi = font_.sizeIndex(12);
            font_.drawRight(name_w + fg, y, nsi, spk, withAlpha(COL_SPEAKER, alpha), 0.75f);
        }
        float yy = y;
        for (const auto& line : en.lines) {
            font_.draw(text_x + fg, yy, en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.75f, true);
            yy += en.line_h;
        }
        if (en.height > 0.0f && zh.height > 0.0f) yy += 2.0f;
        for (const auto& line : zh.lines) {
            font_.draw(text_x + fg, yy, zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.75f, true);
            yy += zh.line_h;
        }
        y -= 7.0f;
    }
}

void Renderer::drawTitleTop(const UiState& ui_state, float eye) {
    // citro2d maps both 400x240 and 800x240 wide targets onto 0..400 logical X.
    // Stereoscopic 3D: background recedes (+eye*5 with +-8px overscan), snow
    // drifts across 3 depth layers, and menu chrome floats gently forward (-eye*2).
    const float bg_shift = eye * 5.0f;
    const float fg = -eye * 2.0f;
    const float bg_x = -8.0f + bg_shift;
    const float bg_w = kTopW + 16.0f;
    if (!drawUiTex(GUI_MAIN_MENU, bg_x, 0, 0.1f, bg_w, kTopH, 1.0f)) {
        uint32_t tid = namedTexture("main_menu");
        C2D_SpriteSheet sheet = (tid != kNoTex) ? getOrLoadTexture(tid) : nullptr;
        if (sheet) {
            C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
            C2D_DrawImageAt(img, bg_x, 0, 0.1f, nullptr, bg_w / img.subtex->width, kTopH / img.subtex->height);
        } else {
            C2D_DrawRectSolid(0, 0, 0.1f, kTopW, kTopH, C2D_Color32(8, 10, 18, 255));
        }
    }

    // Gentle title glow: pulsing warm light band behind the menu column.
    float t = static_cast<float>(osGetTime() % 1000000ULL) / 1000.0f;
    float pulse = 0.5f + 0.5f * std::sin(t * 1.6f);
    C2D_DrawRectSolid(2.0f + fg, 46.0f, 0.35f, 86.0f, 104.0f,
                      C2D_Color32(255, 244, 214, static_cast<uint8_t>(22 + 14 * pulse)));
    C2D_DrawRectSolid(2.0f + fg, 46.0f + 104.0f, 0.35f, 86.0f, 1.0f,
                      C2D_Color32(255, 244, 214, static_cast<uint8_t>(60 + 40 * pulse)));

    drawTitleSnow(eye);

    static const int items[7] = {UI_TITLE_START, UI_TITLE_CONTINUE, UI_TITLE_LOAD, UI_TITLE_GALLERY,
                                 UI_TITLE_SETTINGS, UI_TITLE_CREDITS, UI_TITLE_EXIT};
    int si = font_.sizeIndex(14);
    float y = 58.0f;
    for (int i = 0; i < Renderer::kTitleItemCount; ++i) {
        bool sel = (ui_state.title_cursor == i);
        if (sel) {
            if (!drawUiTex(GUI_BTN_HOVER, 6.0f + fg, y - 2.0f, 0.5f, 78.0f, font_.lineHeight(si) + 4.0f, 0.9f)) {
                C2D_DrawRectSolid(6.0f + fg, y - 2.0f, 0.5f, 78.0f, font_.lineHeight(si) + 4.0f, C2D_Color32(0, 0, 0, 200));
                drawFrame(6.0f + fg, y - 2.0f, 78.0f, font_.lineHeight(si) + 4.0f, COL_WHITE, 1.0f, 0.52f);
            }
        }
        font_.draw(12.0f + fg, y, si, ui(items[i], LangMode::EN_ONLY), sel ? COL_WHITE : COL_MUTED, 0.55f, true);
        y += font_.lineHeight(si) + 8.0f;
    }
}

void Renderer::drawSplashTop(const UiState& ui_state, float eye) {
    const float bg_shift = eye * 3.0f;
    const float bg_x = -6.0f + bg_shift;
    const float bg_w = kTopW + 12.0f;
    const char* name = (ui_state.splash_stage <= 0) ? "mm_extra1" : "mm_extra2";
    C2D_SpriteSheet sheet = getOrLoadTexture(namedTexture(name));
    if (sheet) {
        C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
        C2D_DrawImageAt(img, bg_x, 0, 0.1f, nullptr, bg_w / img.subtex->width, kTopH / img.subtex->height);
    }
}

void Renderer::drawTop(C3D_RenderTarget* target, const RenderState& st, const UiState& ui_state,
                       const GalleryData* gallery, float eye) {
    // citro2d's C2D_SceneSize maps BOTH 240x800 wide and 240x400 normal/3D
    // top targets onto the same 400x240 logical projection. Keep all geometry
    // in 0..400 space; font_ switches to 0.5x-scaled 2:1 glyphs in wide mode.
    font_.setWideMode(wide_mode_);
    C2D_TargetClear(target, C2D_Color32(0, 0, 0, 255));
    C2D_SceneBegin(target);
    const float img_shift = eye * 3.0f;
    const float img_x = -6.0f + img_shift;
    const float img_w = kTopW + 12.0f;
    switch (ui_state.mode) {
        case AppMode::Splash:
            drawSplashTop(ui_state, eye);
            break;
        case AppMode::Title:
            drawTitleTop(ui_state, eye);
            break;
        case AppMode::Gallery: {
            uint32_t tid = ui_state.gallery_tex;
            C2D_SpriteSheet sheet = getOrLoadTexture(tid);
            if (sheet) {
                C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                C2D_DrawImageAt(img, img_x, 0, 0.1f, nullptr, img_w / img.subtex->width, kTopH / img.subtex->height);
            } else if (ui_state.gallery_locked) {
                C2D_SpriteSheet lk = getOrLoadTexture(namedTexture("cglocked"));
                if (lk) {
                    C2D_Image img = C2D_SpriteSheetGetImage(lk, 0);
                    float s = std::min(kTopW / img.subtex->width, kTopH / img.subtex->height);
                    C2D_DrawImageAt(img, (kTopW - img.subtex->width * s) * 0.5f + img_shift,
                                    (kTopH - img.subtex->height * s) * 0.5f, 0.1f, nullptr, s, s);
                }
            }
            break;
        }
        case AppMode::Credits: {
            char name[16];
            snprintf(name, sizeof(name), "bye%d", (ui_state.credits_page % 4) + 1);
            C2D_SpriteSheet sheet = getOrLoadTexture(namedTexture(name));
            if (sheet) {
                C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                C2D_DrawImageAt(img, img_x, 0, 0.1f, nullptr, img_w / img.subtex->width, kTopH / img.subtex->height);
            }
            break;
        }
        case AppMode::Movie:
            if (st.video_player && st.video_player->isPlaying()) {
                st.video_player->draw(1.0f);
            } else {
                font_.drawCentered(kTopW * 0.5f, 100.0f, font_.sizeIndex(16), ui(UI_CUTSCENE, st.lang_mode), COL_MUTED, 0.5f);
                font_.drawCentered(kTopW * 0.5f, 126.0f, font_.sizeIndex(12), ui(UI_PRESS_A, st.lang_mode), COL_MUTED, 0.5f);
            }
            break;
        case AppMode::Game:
        default:
            if (st.show_menu && st.menu_tab == MenuTab::GALLERY) {
                C2D_SpriteSheet sheet = getOrLoadTexture(st.gallery_tex_id);
                if (sheet) {
                    C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                    C2D_DrawImageAt(img, img_x, 0, 0.1f, nullptr, img_w / img.subtex->width, kTopH / img.subtex->height);
                }
            } else {
                drawGameTop(st, eye);
            }
            break;
    }
    (void)gallery;
}

// ---------------------------------------------------------------------------
// bottom screen
// ---------------------------------------------------------------------------
void Renderer::drawHeader(const RenderState& st) {
    C2D_DrawRectSolid(0, 0, 0.20f, kBotW, 30.0f, COL_PANEL);
    C2D_DrawRectSolid(0, 29.0f, 0.22f, kBotW, 1.0f, COL_ACCENT);
    int si = font_.sizeIndex(14);
    int ssi = font_.sizeIndex(12);
    const std::string& ch = st.current_chapter.empty() ? ui(UI_STATUS_STORY, st.lang_mode) : st.current_chapter;
    font_.draw(8.0f, 7.0f, si, ch, COL_WHITE, 0.30f);
    char right[64];
    const char* lang = (st.lang_mode == LangMode::EN_ONLY) ? "EN" : (st.lang_mode == LangMode::BILINGUAL ? "EN/ZH" : "ZH");
    snprintf(right, sizeof(right), "%s  %.0f FPS", lang, st.fps);
    font_.drawRight(kBotW - 8.0f, 9.0f, ssi, right, COL_MUTED, 0.30f);
}

void Renderer::drawFooter(const std::string& hint) {
    int si = font_.sizeIndex(12);
    font_.drawCentered(kBotW * 0.5f, kBotH - font_.lineHeight(si) - 4.0f, si, hint, COL_MUTED, 0.30f);
}

void Renderer::drawDashboard(const RenderState& st) {
    drawHeader(st);
    struct Btn { int label; int sub; uint32_t action; };
    static const Btn btns[9] = {
        {UI_BTN_LANG, UI_SUB_LANG, TA_LANG},
        {UI_BTN_DOCK, UI_SUB_DOCK, TA_DOCK},
        {UI_BTN_PEEK, UI_SUB_PEEK, TA_PEEK},
        {UI_BTN_QSAVE, UI_SUB_QSAVE, TA_QSAVE},
        {UI_BTN_QLOAD, UI_SUB_QLOAD, TA_QLOAD},
        {UI_BTN_AUTO, UI_SUB_AUTO, TA_AUTO},
        {UI_BTN_LOG, UI_SUB_LOG, TA_LOG},
        {UI_BTN_HIDE, UI_SUB_HIDE, TA_HIDE},
        {UI_BTN_MENU, UI_SUB_MENU, TA_MENU},
    };
    for (int i = 0; i < 9; ++i) {
        float x = 10.0f + static_cast<float>(i % 3) * 102.0f;
        float y = 40.0f + static_cast<float>(i / 3) * 50.0f;
        bool active = false;
        std::string sub = ui(btns[i].sub, st.lang_mode);
        if (i == 0) {
            sub = (st.lang_mode == LangMode::EN_ONLY) ? "EN" : (st.lang_mode == LangMode::BILINGUAL ? "EN+ZH" : "ZH");
        } else if (i == 1) {
            sub = (st.subtitle_dock == SubtitleDock::TOP_SCREEN) ? ui(UI_DOCK_TOP, st.lang_mode)
                                                                 : ui(UI_DOCK_BOTTOM, st.lang_mode);
        } else if (i == 2) {
            active = (st.peek_zh_held || st.peek_zh_toggled);
        } else if (i == 5) {
            active = st.auto_play;
        } else if (i == 7) {
            active = st.hide_ui;
        }
        drawButton(x, y, 96.0f, 44.0f, ui(btns[i].label, st.lang_mode), sub, active, true, btns[i].action);
    }
    int si = font_.sizeIndex(12);
    std::string bgm = st.current_bgm_name.empty() ? ui(UI_STATUS_NONE, st.lang_mode) : st.current_bgm_name;
    font_.draw(10.0f, 194.0f, si, ui(UI_STATUS_BGM, st.lang_mode) + ": " + bgm, COL_MUTED, 0.30f);
    drawFooter(ui(UI_HINT_GAME, st.lang_mode));
}

void Renderer::drawReader(const RenderState& st) {
    drawHeader(st);
    bool show_en = (st.lang_mode != LangMode::ZH_ONLY);
    bool show_zh = (st.lang_mode != LangMode::EN_ONLY) || st.peek_zh_held || st.peek_zh_toggled;
    static const std::vector<int> en_px = {16, 14, 12};
    static const std::vector<int> zh_px = {14, 12};
    TextBlock en, zh;
    std::string en_text, zh_text;
    revealTruncate(st, en_text, zh_text);
    if (show_en) en = layoutText(en_text, kBotW - 20.0f, 6, en_px);
    if (show_zh) zh = layoutText(zh_text, kBotW - 20.0f, 5, zh_px);
    C2D_DrawRectSolid(4, 34, 0.25f, kBotW - 8.0f, 162.0f, COL_PANEL);
    drawFrame(4, 34, kBotW - 8.0f, 162.0f, C2D_Color32(190, 194, 204, 200), 1.0f, 0.27f);
    regions_.push_back({4, 34, kBotW - 8.0f, 162.0f, TA_NEXT});
    float y = 40.0f;
    const std::string& spk = (st.lang_mode == LangMode::ZH_ONLY) ? st.speaker_zh : st.speaker_en;
    if (!spk.empty()) {
        font_.draw(10.0f, y, font_.sizeIndex(14), spk, COL_SPEAKER, 0.30f);
        y += font_.lineHeight(font_.sizeIndex(14)) + 2.0f;
    }
    for (const auto& line : en.lines) {
        font_.draw(10.0f, y, en.size_idx, line, COL_WHITE, 0.30f, true);
        y += en.line_h;
    }
    if (en.height > 0.0f && zh.height > 0.0f) y += 3.0f;
    for (const auto& line : zh.lines) {
        font_.draw(10.0f, y, zh.size_idx, line, COL_ZH, 0.30f, true);
        y += zh.line_h;
    }
    static const int labels[5] = {UI_BTN_LANG, UI_BTN_DOCK, UI_BTN_AUTO, UI_BTN_LOG, UI_BTN_MENU};
    static const uint32_t actions[5] = {TA_LANG, TA_DOCK, TA_AUTO, TA_LOG, TA_MENU};
    for (int i = 0; i < 5; ++i) {
        bool active = (i == 2 && st.auto_play);
        drawButton(6.0f + i * 62.0f, 202.0f, 58.0f, 28.0f, ui(labels[i], st.lang_mode), "", active, true, actions[i]);
    }
}

void Renderer::drawBacklog(const RenderState& st, const std::vector<BilingualLine>& backlog) {
    drawHeader(st);
    C2D_DrawRectSolid(4, 34, 0.25f, kBotW - 8.0f, 186.0f, COL_PANEL);
    drawFrame(4, 34, kBotW - 8.0f, 186.0f, C2D_Color32(190, 194, 204, 200), 1.0f, 0.27f);
    int si = font_.sizeIndex(12);
    font_.draw(10.0f, 38.0f, si, ui(UI_BACKLOG_TITLE, st.lang_mode), COL_SPEAKER, 0.30f);
    regions_.push_back({4, 34, kBotW - 8.0f, 93.0f, TA_BACKLOG_UP});
    regions_.push_back({4, 127, kBotW - 8.0f, 93.0f, TA_BACKLOG_DOWN});
    regions_.push_back({kBotW - 60.0f, 34.0f, 56.0f, 24.0f, TA_BACKLOG_CLOSE});

    int total = static_cast<int>(backlog.size());
    int start = total - 1 - st.backlog_scroll;
    float y = 56.0f;
    static const std::vector<int> en_px = {12};
    static const std::vector<int> zh_px = {12};
    const bool show_en = (st.lang_mode != LangMode::ZH_ONLY);
    const bool show_zh = (st.lang_mode != LangMode::EN_ONLY);
    for (int i = start; i >= 0 && y < 208.0f; --i) {
        const BilingualLine& ln = backlog[i];
        const std::string& spk = (st.lang_mode == LangMode::ZH_ONLY) ? ln.speaker_zh : ln.speaker_en;
        float h = spk.empty() ? 0.0f : font_.lineHeight(si);
        TextBlock en, zh;
        if (show_en && !ln.text_en.empty()) {
            en = layoutText(ln.text_en, kBotW - 24.0f, 4, en_px);
            h += en.height;
        }
        if (show_zh && !ln.text_zh.empty()) {
            zh = layoutText(ln.text_zh, kBotW - 24.0f, 4, zh_px);
            h += zh.height;
        }
        if (y + h > 214.0f && y > 56.0f) break;
        if (!spk.empty()) {
            font_.draw(12.0f, y, si, spk, COL_SPEAKER, 0.30f);
            y += font_.lineHeight(si);
        }
        for (const auto& line : en.lines) {
            if (y + en.line_h > 214.0f) break;
            font_.draw(12.0f, y, en.size_idx, line, COL_WHITE, 0.30f);
            y += en.line_h;
        }
        for (const auto& line : zh.lines) {
            if (y + zh.line_h > 214.0f) break;
            font_.draw(12.0f, y, zh.size_idx, line, COL_ZH, 0.30f);
            y += zh.line_h;
        }
        y += 4.0f;
    }
    drawFooter(ui(UI_HINT_BACKLOG, st.lang_mode));
}

void Renderer::drawSettingsList(const RenderState& st) {
    static const int labels[Renderer::kSettingsItemCount] = {
        UI_OPT_LANGUAGE, UI_OPT_DOCK, UI_OPT_BGM, UI_OPT_SFX, UI_OPT_AUTO, UI_OPT_SCREEN, UI_MENU_RESUME};
    int si = font_.sizeIndex(14);
    int ssi = font_.sizeIndex(12);
    constexpr float kBarX = 148.0f, kBarW = 100.0f, kBarH = 8.0f;
    constexpr float kAutoMin = 0.2f, kAutoMax = 5.0f;
    for (int i = 0; i < Renderer::kSettingsItemCount; ++i) {
        float y = Renderer::kSettingsStartY + static_cast<float>(i) * Renderer::kSettingsRowH;
        bool sel = (st.menu_cursor == i);
        regions_.push_back({8.0f, y, kBotW - 16.0f, Renderer::kSettingsBoxH,
                             TA_ROW0 + static_cast<uint32_t>(i)});
        if (i == 6) {
            // Return: highlighted outlined card, centered.
            constexpr float cardW = 140.0f;
            float cardX = (kBotW - cardW) * 0.5f;
            if (!drawUiTex(GUI_BTN_HOVER, cardX, y, 0.30f, cardW, Renderer::kSettingsBoxH, 1.0f))
                if (sel) C2D_DrawRectSolid(cardX, y, 0.30f, cardW, Renderer::kSettingsBoxH, COL_BTN_ON);
            drawFrame(cardX, y, cardW, Renderer::kSettingsBoxH,
                      sel ? COL_WHITE : C2D_Color32(120, 126, 140, 200), sel ? 2.0f : 1.0f, 0.31f);
            font_.drawCentered(kBotW * 0.5f, y + (Renderer::kSettingsBoxH - 14.0f) * 0.5f, si,
                                ui(labels[i], st.lang_mode), sel ? COL_WHITE : COL_MUTED, 0.32f);
            continue;
        }
        if (sel && !drawUiTex(GUI_BTN_HOVER, 8.0f, y, 0.30f, kBotW - 16.0f, Renderer::kSettingsBoxH, 1.0f))
            if (sel) C2D_DrawRectSolid(8.0f, y, 0.30f, kBotW - 16.0f, Renderer::kSettingsBoxH, COL_BTN_ON);
        float textY = y + (Renderer::kSettingsBoxH - 14.0f) * 0.5f;
        font_.draw(14.0f, textY, si, ui(labels[i], st.lang_mode), sel ? COL_WHITE : COL_MUTED, 0.32f);
        float valY = y + (Renderer::kSettingsBoxH - 12.0f) * 0.5f;
        char val[48];
        if (i == 0) {
            snprintf(val, sizeof(val), "< %s >", ui(st.lang_mode == LangMode::EN_ONLY ? UI_LANG_EN :
                                                   (st.lang_mode == LangMode::BILINGUAL ? UI_LANG_BI : UI_LANG_ZH),
                                                   st.lang_mode).c_str());
        } else if (i == 1) {
            snprintf(val, sizeof(val), "< %s >", ui(st.subtitle_dock == SubtitleDock::TOP_SCREEN ? UI_DOCK_TOP : UI_DOCK_BOTTOM,
                                                   st.lang_mode).c_str());
        } else if (i == 5) {
            // 0 = Auto (3D slider -> 3D Stereo / Wide 2D), 1 = Lock Wide 2D
            const char* mode_lbl = (st.screen_mode == 0)
                ? ui(UI_SCREEN_3D, st.lang_mode).c_str()
                : ui(UI_SCREEN_WIDE, st.lang_mode).c_str();
            snprintf(val, sizeof(val), "< %s >", mode_lbl);
        } else {
            // Rows 2/3/4: progress bar x=148..248 plus right-side value.
            float frac = 0.0f;
            if (i == 2) {
                frac = std::clamp(st.music_vol, 0.0f, 1.0f);
                snprintf(val, sizeof(val), "%d%%", static_cast<int>(st.music_vol * 100.0f + 0.5f));
            } else if (i == 3) {
                frac = std::clamp(st.sound_vol, 0.0f, 1.0f);
                snprintf(val, sizeof(val), "%d%%", static_cast<int>(st.sound_vol * 100.0f + 0.5f));
            } else {
                frac = std::clamp((st.auto_delay - kAutoMin) / (kAutoMax - kAutoMin), 0.0f, 1.0f);
                snprintf(val, sizeof(val), "%.1f%s", st.auto_delay, ui(UI_SEC_SHORT, st.lang_mode).c_str());
            }
            float barY = y + (Renderer::kSettingsBoxH - kBarH) * 0.5f;
            C2D_DrawRectSolid(kBarX, barY, 0.31f, kBarW, kBarH, C2D_Color32(30, 34, 46, 255));
            C2D_DrawRectSolid(kBarX, barY, 0.32f, kBarW * frac, kBarH, COL_ACCENT);
        }
        font_.drawRight(306.0f, valY, ssi, val, sel ? COL_WHITE : COL_MUTED, 0.32f);
    }
}

void Renderer::drawGalleryBottom(const UiState& ui_state, const GalleryData* gallery, int cursor, int scroll,
                                 uint32_t* out_tex, bool* out_locked) {
    drawHeader(RenderState{});
    int total = gallery ? static_cast<int>(gallery->entries.size()) : 0;
    const int cols = 3, rows = 3;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            int idx = scroll + r * cols + c;
            float x = 6.0f + c * 104.0f;
            float y = 62.0f + r * 52.0f;   // T06b: first row clear of the tab bar (34..56)
            regions_.push_back({x, y, 100.0f, 48.0f, TA_ROW0 + static_cast<uint32_t>(r * cols + c)});
            if (idx >= total) {
                C2D_DrawRectSolid(x, y, 0.28f, 100.0f, 48.0f, C2D_Color32(14, 17, 26, 140));
                continue;
            }
            bool unlocked = gallery->unlocked[idx] != 0;
            C2D_SpriteSheet sheet = nullptr;
            if (unlocked) sheet = getOrLoadThumb(gallery->entries[idx].thumb);
            if (!sheet) sheet = getOrLoadTexture(namedTexture("cglocked"));
            if (sheet) {
                C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                C2D_DrawImageAt(img, x, y, 0.28f, nullptr, 100.0f / img.subtex->width, 48.0f / img.subtex->height);
            } else {
                C2D_DrawRectSolid(x, y, 0.28f, 100.0f, 48.0f, C2D_Color32(20, 24, 34, 255));
            }
            bool sel = (idx == cursor);
            drawFrame(x, y, 100.0f, 48.0f, sel ? COL_WHITE : C2D_Color32(120, 126, 140, 200), sel ? 2.0f : 1.0f, 0.30f);
        }
    }
    if (total > 0) {
        int idx = std::clamp(cursor, 0, total - 1);
        if (out_tex) *out_tex = gallery->entries[idx].tex;
        if (out_locked) *out_locked = gallery->unlocked[idx] == 0;
    }
    drawFooter(ui(UI_HINT_GALLERY, ui_state.mode == AppMode::Gallery ? LangMode::EN_ONLY : LangMode::EN_ONLY));
}

void Renderer::drawSystemMenu(const RenderState& st, const std::vector<std::string>& chapters,
                              const SlotInfo* slots, const GalleryData* gallery) {
    drawHeader(st);
    static const int tabs[5] = {UI_TAB_SAVE, UI_TAB_LOAD, UI_TAB_CHAPTERS, UI_TAB_GALLERY, UI_TAB_SETTINGS};
    for (int i = 0; i < 5; ++i) {
        float x = 4.0f + i * 63.0f;
        bool sel = (static_cast<int>(st.menu_tab) == i);
        regions_.push_back({x, 34.0f, 61.0f, 22.0f, TA_TAB0 + static_cast<uint32_t>(i)});
        C2D_DrawRectSolid(x, 34.0f, 0.28f, 61.0f, 22.0f, sel ? COL_BTN_ON : COL_BTN);
        drawFrame(x, 34.0f, 61.0f, 22.0f, sel ? COL_WHITE : C2D_Color32(190, 194, 204, 200), 1.0f, 0.30f);
        font_.drawCentered(x + 30.5f, 38.0f, font_.sizeIndex(12), ui(tabs[i], st.lang_mode), COL_WHITE, 0.32f);
    }

    C2D_DrawRectSolid(4, 58, 0.25f, kBotW - 8.0f, 158.0f, COL_PANEL);
    drawFrame(4, 58, kBotW - 8.0f, 158.0f, C2D_Color32(190, 194, 204, 200), 1.0f, 0.27f);
    regions_.push_back({4, 58, kBotW - 8.0f, 30.0f, TA_MENU_UP});
    regions_.push_back({4, 186, kBotW - 8.0f, 30.0f, TA_MENU_DOWN});

    int si = font_.sizeIndex(12);
    char line[160];
    if (st.menu_tab == MenuTab::SAVE || st.menu_tab == MenuTab::LOAD) {
        bool is_save = (st.menu_tab == MenuTab::SAVE);
        int page = (st.menu_cursor / 6) * 6;
        for (int i = 0; i < 6 && (page + i) < 12; ++i) {
            int slot = page + i + 1;
            bool sel = (st.menu_cursor == page + i);
            float y = 64.0f + i * 24.0f;
            if (sel && !drawUiTex(GUI_BTN_HOVER, 8.0f, y - 3.0f, 0.30f, kBotW - 16.0f, 22.0f, 1.0f))
                if (sel) C2D_DrawRectSolid(8.0f, y - 3.0f, 0.30f, kBotW - 16.0f, 22.0f, COL_BTN_ON);
            regions_.push_back({8.0f, y - 3.0f, kBotW - 16.0f, 22.0f, TA_ROW0 + static_cast<uint32_t>(i)});
            const SlotInfo& info = slots ? slots[slot] : SlotInfo{};
            std::string prev = info.exists ? info.preview : ui(UI_SLOT_EMPTY, st.lang_mode);
            snprintf(line, sizeof(line), "%02d  %s", slot, prev.c_str());
            font_.draw(14.0f, y, si, line, sel ? COL_WHITE : COL_MUTED, 0.32f);
            (void)is_save;
        }
    } else if (st.menu_tab == MenuTab::CHAPTERS) {
        int total = static_cast<int>(chapters.size());
        int page = (st.menu_cursor / 6) * 6;
        for (int i = 0; i < 6 && (page + i) < total; ++i) {
            int idx = page + i;
            bool sel = (st.menu_cursor == idx);
            float y = 64.0f + i * 24.0f;
            if (sel && !drawUiTex(GUI_BTN_HOVER, 8.0f, y - 3.0f, 0.30f, kBotW - 16.0f, 22.0f, 1.0f))
                if (sel) C2D_DrawRectSolid(8.0f, y - 3.0f, 0.30f, kBotW - 16.0f, 22.0f, COL_BTN_ON);
            regions_.push_back({8.0f, y - 3.0f, kBotW - 16.0f, 22.0f, TA_ROW0 + static_cast<uint32_t>(i)});
            snprintf(line, sizeof(line), "%02d  %s", idx + 1, chapters[idx].c_str());
            font_.draw(14.0f, y, si, line, sel ? COL_WHITE : COL_MUTED, 0.32f);
        }
    } else if (st.menu_tab == MenuTab::GALLERY) {
        UiState tmp;
        tmp.mode = AppMode::Game;
        uint32_t tex = kNoTex;
        bool locked = false;
        // The gallery grid lives on the bottom screen; the top screen shows the selection.
        drawGalleryBottom(tmp, gallery, st.gallery_index, (st.gallery_index / 9) * 9, &tex, &locked);
        // drawGalleryBottom re-drew the header; that is fine visually.
    } else {
        drawSettingsList(st);
    }
    // T06b: uniform 3-button footer on every system-menu tab (Y=218..237).
    drawButton(  6.0f, 218.0f, 98.0f, 19.0f, ui(UI_MENU_RESUME, st.lang_mode), "", false, true, TA_MENU_RESUME);
    drawButton(111.0f, 218.0f, 98.0f, 19.0f, ui(UI_MENU_RETURN_TITLE, st.lang_mode), "", false, true, TA_MENU_TITLE);
    drawButton(216.0f, 218.0f, 98.0f, 19.0f, ui(UI_MENU_EXIT_GAME, st.lang_mode), "", false, true, TA_MENU_EXIT);
    // Exit button: dark-red border emphasis.
    drawFrame(216.0f, 218.0f, 98.0f, 19.0f, C2D_Color32(168, 38, 38, 235), 1.5f, 0.33f);
}

void Renderer::drawTitleBottom(const UiState& ui_state, const RenderState& st) {
    RenderState dummy;
    dummy.current_chapter = ui(UI_TITLE_VERSION, LangMode::EN_ONLY);
    dummy.fps = st.fps;
    drawHeader(dummy);
    uint32_t logo = namedTexture("zatotitle");
    C2D_SpriteSheet sheet = getOrLoadTexture(logo);
    if (sheet) {
        C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
        float s = std::min(200.0f / img.subtex->width, 96.0f / img.subtex->height);
        C2D_DrawImageAt(img, (kBotW - img.subtex->width * s) * 0.5f, 34.0f, 0.25f, nullptr, s, s);
    }
    if (ui_state.settings_open) {
        drawSettingsList(st);
        drawFooter(ui(UI_HINT_MENU, LangMode::EN_ONLY));
        return;
    }
    static const int items[7] = {UI_TITLE_START, UI_TITLE_CONTINUE, UI_TITLE_LOAD, UI_TITLE_GALLERY,
                                 UI_TITLE_SETTINGS, UI_TITLE_CREDITS, UI_TITLE_EXIT};
    // T06b: 7 items evenly spaced at y = 96 + i*19, 17px tall (Y=96..227 < 240),
    // touch regions 1:1 with the drawn buttons via drawButton().
    for (int i = 0; i < Renderer::kTitleItemCount; ++i) {
        float y = 96.0f + i * 19.0f;
        drawButton(60.0f, y, 200.0f, 17.0f, ui(items[i], LangMode::EN_ONLY), "",
                   ui_state.title_cursor == i, true, TA_TITLE0 + static_cast<uint32_t>(i));
    }
    drawFooter(ui(UI_TITLE_HINT, LangMode::EN_ONLY));
}

void Renderer::drawCreditsBottom(const UiState& ui_state, const RenderState& st) {
    // Copyright / port notice (never interrupts gameplay; Credits screen only).
    const bool zh = (st.lang_mode != LangMode::EN_ONLY);
    RenderState hdr = st;
    hdr.current_chapter = ui(UI_CREDITS_TITLE, st.lang_mode);
    drawHeader(hdr);
    const int si = font_.sizeIndex(12);
    font_.drawCentered(kBotW * 0.5f, 58.0f, font_.sizeIndex(14), "Z.A.T.O.", COL_WHITE, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 76.0f, si,
                       zh ? "\xe6\x88\x91\xe7\x88\xb1\xe8\xbf\x99\xe4\xb8\x96\xe7\x95\x8c\xe5\x8f\x8a\xe5\x85\xb6\xe4\xb8\x87\xe7\x89\xa9"
                          : "I Love the World and Everything In It", COL_MUTED, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 100.0f, si,
                       zh ? "\xe5\x8e\x9f\xe4\xbd\x9c\xe7\x89\x88\xe6\x9d\x83 \xc2\xa9 FERRY // NOPANAMAMAN"
                          : "Original Game \xc2\xa9 FERRY // NOPANAMAMAN", COL_MUTED, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 118.0f, si,
                       zh ? "\xe9\x9d\x9e\xe5\xae\x98\xe6\x96\xb9 3DS \xe7\xa7\xbb\xe6\xa4\x8d\xef\xbc\x9astarrim"
                          : "Unofficial 3DS Port: starrim", COL_MUTED, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 136.0f, si,
                       zh ? "\xe4\xbb\x85\xe4\xbe\x9b\xe5\xad\xa6\xe4\xb9\xa0\xe4\xba\xa4\xe6\xb5\x81\xef\xbc\x8c\xe6\x97\xa0\xe6\x84\x8f\xe4\xbe\xb5\xe7\x8a\xaf\xe7\x89\x88\xe6\x9d\x83\xef\xbc\x8c\xe7\x89\x88\xe6\x9d\x83\xe5\xbd\x92\xe5\x8e\x9f\xe4\xbd\x9c\xe8\x80\x85\xe6\x89\x80\xe6\x9c\x89"
                          : "Fan port only. No copyright infringement intended.", COL_MUTED, 0.30f);
    char page[32];
    snprintf(page, sizeof(page), "%d / 4", (ui_state.credits_page % 4) + 1);
    font_.drawCentered(kBotW * 0.5f, 168.0f, si, page, COL_WHITE, 0.30f);
    drawButton(40.0f, 196.0f, 110.0f, 24.0f, ui(UI_PRESS_A, st.lang_mode), "", false, true, TA_CREDITS_NEXT);
    drawButton(170.0f, 196.0f, 110.0f, 24.0f, ui(UI_MENU_TITLE, st.lang_mode), "", false, true, TA_CREDITS_BACK);
}

void Renderer::drawSplashBottom() {
    C2D_TargetClear(bottom_, C2D_Color32(0, 0, 0, 255));
    C2D_SceneBegin(bottom_);
}

void Renderer::drawMovieBottom(const RenderState& st) {
    C2D_TargetClear(bottom_, C2D_Color32(5, 7, 12, 255));
    C2D_SceneBegin(bottom_);

    const int si14 = font_.sizeIndex(14);
    const int si12 = font_.sizeIndex(12);
    font_.drawCentered(kBotW * 0.5f, 82.0f, si14, "Z.A.T.O. // OPENING",
                       C2D_Color32(220, 232, 245, 255), 0.5f, true);

    float prog = (st.video_player) ? st.video_player->progress() : 0.0f;
    if (prog < 0.0f) prog = 0.0f;
    if (prog > 1.0f) prog = 1.0f;
    const float bar_x = 40.0f, bar_y = 118.0f, bar_w = 240.0f, bar_h = 6.0f;
    C2D_DrawRectSolid(bar_x, bar_y, 0.4f, bar_w, bar_h, C2D_Color32(34, 42, 56, 255));
    if (prog > 0.001f) {
        C2D_DrawRectSolid(bar_x, bar_y, 0.45f, bar_w * prog, bar_h,
                          C2D_Color32(130, 185, 235, 255));
    }

    const std::string hint = ui(UI_MOVIE_SKIP_HINT, st.lang_mode);
    font_.drawCentered(kBotW * 0.5f, 144.0f, si12, hint,
                       C2D_Color32(175, 190, 210, 255), 0.5f, false);

    // Tap anywhere on the bottom screen to skip opening movie.
    regions_.push_back({0.0f, 0.0f, kBotW, kBotH, TA_MOVIE_SKIP});
}

void Renderer::drawBottom(const RenderState& st, const UiState& ui_state,
                          const std::vector<BilingualLine>& backlog,
                          const std::vector<std::string>& chapters,
                          const SlotInfo* slots, const GalleryData* gallery) {
    // Bottom screen is always 320x240: no wide doubling for text or geometry.
    font_.setWideMode(false);
    if (ui_state.mode == AppMode::Splash) { drawSplashBottom(); return; }
    if (ui_state.mode == AppMode::Movie) { drawMovieBottom(st); return; }

    C2D_TargetClear(bottom_, C2D_Color32(6, 8, 12, 255));
    C2D_SceneBegin(bottom_);

    // Soft Steam-original game_menu backdrop behind the bottom-screen menus
    // (title menu, pause/system menu, dashboard); row panels blend on top.
    if (ui_state.mode == AppMode::Title || ui_state.mode == AppMode::Game)
        drawUiTex(GUI_GAME_MENU, 0, 0, 0.05f, kBotW, kBotH, 0.9f);

    switch (ui_state.mode) {
        case AppMode::Title:
            drawTitleBottom(ui_state, st);
            break;
        case AppMode::Gallery:
            drawGalleryBottom(ui_state, gallery, ui_state.gallery_cursor, ui_state.gallery_scroll, nullptr, nullptr);
            break;
        case AppMode::Credits:
            drawCreditsBottom(ui_state, st);
            break;
        case AppMode::Game:
        default:
            if (st.show_menu) drawSystemMenu(st, chapters, slots, gallery);
            else if (st.show_backlog) drawBacklog(st, backlog);
            else if (st.subtitle_dock == SubtitleDock::BOTTOM_SCREEN) drawReader(st);
            else drawDashboard(st);
            break;
    }
}

// ---------------------------------------------------------------------------
// frame
// ---------------------------------------------------------------------------
void Renderer::renderFrame(const RenderState& st, const UiState& ui_state,
                           const std::vector<BilingualLine>& backlog,
                           const std::vector<std::string>& chapters,
                           const SlotInfo* slots, const GalleryData* gallery) {
    regions_.clear();
    pumpPreload();

    float slider = can_wide_ ? osGet3DSliderState() : 0.0f;
    if (can_wide_) {
        // screen_mode == 1 locks sharp 800x240 Wide 2D even if the 3D slider
        // is bumped; screen_mode == 0 (Auto) seamlessly follows the 3D slider
        // with hysteresis (leave 3D < 0.03, enter 3D > 0.08, 8-frame debounce).
        bool want_3d = false;
        if (st.screen_mode == 0) {
            want_3d = is_3d_ ? (slider > 0.03f) : (slider > 0.08f);
        }
        if (want_3d != is_3d_) {
            if (++mode_debounce_ >= 8) {
                mode_debounce_ = 0;
                C3D_FrameSync();
                // Rebuilds targets and flushes both buffers clean (T06a).
                setWideMode(!want_3d);
            }
        } else {
            mode_debounce_ = 0;
        }
    } else {
        mode_debounce_ = 0;  // Old 2DS: stay locked at 400x240 normal mode.
    }

    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    if (is_3d_ && top_right_) {
        const float eye_mag = slider * std::clamp(st.stereo_depth, 0.25f, 1.8f);
        drawTop(top_left_, st, ui_state, gallery, -eye_mag);
        drawTop(top_right_, st, ui_state, gallery, eye_mag);
    } else {
        drawTop(top_left_, st, ui_state, gallery, 0.0f);
    }
    drawBottom(st, ui_state, backlog, chapters, slots, gallery);
    C3D_FrameEnd(0);
}

uint32_t Renderer::hitTest(uint16_t x, uint16_t y) const {
    for (auto it = regions_.rbegin(); it != regions_.rend(); ++it) {
        if (x >= it->x && x <= it->x + it->w && y >= it->y && y <= it->y + it->h) return it->action;
    }
    return TA_NONE;
}

void Renderer::capture(gfxScreen_t screen, gfx3dSide_t side, std::vector<uint8_t>& rgba, int& w, int& h) {
    u16 fw = 0, fh = 0;
    u8* fb = gfxGetFramebuffer(screen, side, &fw, &fh);
    if (!fb || fw == 0 || fh == 0) {
        w = h = 0;
        rgba.clear();
        return;
    }
    w = fw;
    h = fh;
    rgba.assign(fb, fb + static_cast<size_t>(w) * h * 4);
}

} // namespace zato
