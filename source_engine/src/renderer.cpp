#include "renderer.h"
#include "poem_overlay.h"
#include <ctime>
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

// Soviet Cold-War Archive Design Tokens (Dark Crimson + Gold + Pure White)
constexpr uint32_t COL_BG      = C2D_Color32(11, 11, 13, 255);
constexpr uint32_t COL_PANEL   = C2D_Color32(11, 11, 13, 238);
constexpr uint32_t COL_WHITE   = C2D_Color32(230, 226, 216, 255);
constexpr uint32_t COL_MUTED   = C2D_Color32(230, 226, 216, 188);
constexpr uint32_t COL_LINE    = C2D_Color32(58, 56, 52, 255);
constexpr uint32_t COL_AMBER   = C2D_Color32(216, 184, 106, 255);
constexpr uint32_t COL_SPEAKER = C2D_Color32(216, 184, 106, 255);
constexpr uint32_t COL_ZH      = C2D_Color32(230, 226, 216, 255);
constexpr uint32_t COL_ACCENT  = C2D_Color32(158, 42, 43, 255);
constexpr uint32_t COL_BTN     = C2D_Color32(11, 11, 13, 230);
constexpr uint32_t COL_BTN_ON  = C2D_Color32(158, 42, 43, 245);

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
namespace {
// Typewriter reveal: EN and ZH carry independent character cursors so a long
// translation can never cut the other language short. Once reveal_done (or
// fast_skip) is set both strings are shown in full.
std::string visibleText(const std::string& src) {
    std::string out;
    bool tag=false;
    for (char c:src) {
        if (c=='{') tag=true;
        if (!tag) out+=c;
        if (c=='}') tag=false;
    }
    return out;
}

// Wrap the complete sentence, including styled runs, before revealing glyphs.
void revealBlock(TextBlock& block, size_t count, const std::string& source) {
    const auto plain=visibleText(source);
    size_t offset=0, before=0;
    for (auto& line:block.lines) {
        const auto text=visibleText(line);
        auto start=plain.find(text,offset);
        if (start!=std::string::npos) {
            before+=utf8CharCount(plain.substr(offset,start-offset));
            offset=start+text.size();
        }
        line=utf8Prefix(line,count>before?count-before:0);
        before+=utf8CharCount(text);
    }
}
} // namespace

// ---------------------------------------------------------------------------
// init / shutdown
// ---------------------------------------------------------------------------
bool Renderer::init(const UiText* ui, const HardwareProfile& hw) {
    ui_ = ui;
    hw_ = hw;
    gfxInitDefault();
    can_wide_ = hw_.supports_wide;
    can_3d_ = hw_.supports_3d;
    // Start in mono before restoring saved wide/stereo preferences.
    is_3d_ = wide_mode_ = false;
    mode_debounce_ = 0;
    gfxSet3D(false);

    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(8192);
    C2D_Prepare();

    recreateTargets();

    if (!font_.load("romfs:/font/font.bin", "romfs:/font/atlas_%d.t3x")) return false;

    // Two full pure-black presented frames right after the targets exist:
    // flushes every double-buffered framebuffer so boot never shows stale
    // top/bottom overlap garbage (T06a).
    clearBootBuffers();

    // Persistent Steam-original GUI sheets; each slot is null-safe and every
    // draw site falls back to the old solid-rectangle look when missing.
    // All 8 core sheets warm-load here up front: no first-frame disk hitch.
    loadUiTextures();
    if (!subtitles_.load("romfs:/intro_subs.zsub")) logLine("[op] missing or invalid track");

    max_cache_slots_ = hw_.texCacheMaxSlots();
    max_cache_bytes_ = hw_.texCacheMaxBytes();
    cache_bytes_ = 0;
    cache_hits_ = 0;
    cache_misses_ = 0;

    // Snow particle groups mirror the original SnowBlossom parameters
    // (speeds scaled from 1280x720 to 400x240, scaled down for Compact tier).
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
    const int target_snow = hw_.maxSnowParticles();
    const float snow_scale = static_cast<float>(target_snow) / 470.0f;
    srand(12345);
    for (int g = 0; g < 7; ++g) {
        SnowGroup& grp = groups_[g];
        grp.count = std::max(1, static_cast<int>(defs[g].n * snow_scale + 0.5f));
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
        C2D_TargetClear(top_left_, C2D_Color32(11, 11, 13, 255));
        if (top_right_) C2D_TargetClear(top_right_, C2D_Color32(11, 11, 13, 255));
        if (bottom_) C2D_TargetClear(bottom_, C2D_Color32(11, 11, 13, 255));
        C3D_FrameEnd(0);
        gspWaitForVBlank();
    }
}

void Renderer::setWideMode(bool wide, bool mono) {
    if (!can_wide_) wide = false;
    if (wide_mode_ == wide && is_3d_ == (can_3d_ && !wide && !mono)) return;
    wide_mode_ = wide;
    is_3d_ = can_3d_ && !wide && !mono;
    // Mutually exclusive: one gfxTopMode write only (0=2D, 1=3D, 2=WIDE).
    if (is_3d_)          gfxSet3D(true);
    else if (wide_mode_) gfxSetWide(true);
    else                 gfxSet3D(false);
    recreateTargets();
    // Kill residue stacking across the wide/3D rebuild (T06a).
    clearBootBuffers();
}

void Renderer::applyConfig(const RenderState& st) {
    const float slider = can_3d_ ? osGet3DSliderState() : 0.0f;
    // Some emulators present only the left 400 columns of an 800px target.
    // Both slider positions use 400 logical columns unless Wide is explicit.
    const bool stereo = st.screen_mode == 0 && slider > 0.08f;
    setWideMode(st.screen_mode == 1, !stereo);
}

void Renderer::setManifests(std::vector<std::string> tex, std::vector<std::string> thumb) {
    tex_manifest_ = std::move(tex);
    thumb_manifest_ = std::move(thumb);
}

void Renderer::setNamedTexture(const std::string& name, uint32_t id) { named_[name] = id; }

void Renderer::setLineTables(const StringTable* en, const StringTable* zh) {
    lines_en_ = en;
    lines_zh_ = zh;
    zh_count_ = 0;
    if (zh) for (const auto& line : zh->entries) if (!line.empty()) ++zh_count_;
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

static size_t estimateSheetBytes(C2D_SpriteSheet sheet) {
    if (!sheet) return 0;
    size_t n = C2D_SpriteSheetCount(sheet);
    if (n == 0) return 0;
    C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
    if (!img.tex) return 0;
    size_t px = static_cast<size_t>(img.tex->width) * img.tex->height;
    size_t bpp_bits = 16;
    switch (img.tex->fmt) {
        case GPU_RGBA8:  bpp_bits = 32; break;
        case GPU_ETC1:   bpp_bits = 4;  break;
        case GPU_ETC1A4: bpp_bits = 8;  break;
        case GPU_A8:     bpp_bits = 8;  break;
        default:         bpp_bits = 16; break;
    }
    return (px * bpp_bits) / 8;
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
            e.bytes = estimateSheetBytes(sheet);
            cache_[item.id] = e;
            cache_bytes_ += e.bytes;

            while ((cache_.size() > max_cache_slots_ || cache_bytes_ > max_cache_bytes_) && cache_.size() > 1) {
                auto oldest = cache_.begin();
                for (auto jt = cache_.begin(); jt != cache_.end(); ++jt) {
                    if (jt->second.last_use < oldest->second.last_use) oldest = jt;
                }
                cache_bytes_ = (cache_bytes_ >= oldest->second.bytes) ? (cache_bytes_ - oldest->second.bytes) : 0;
                if (oldest->second.sheet) C2D_SpriteSheetFree(oldest->second.sheet);
                cache_.erase(oldest);
            }
        }
    }
}

C2D_SpriteSheet Renderer::getOrLoadTexture(uint32_t tex_id) {
    if (tex_id == kNoTex || tex_id >= tex_manifest_.size()) return nullptr;
    auto it = cache_.find(tex_id);
    if (it != cache_.end()) {
        it->second.last_use = ++use_counter_;
        ++cache_hits_;
        return it->second.sheet;
    }
    ++cache_misses_;
    C2D_SpriteSheet sheet = C2D_SpriteSheetLoad(tex_manifest_[tex_id].c_str());
    if (!sheet) return nullptr;
    CacheEntry e;
    e.sheet = sheet;
    e.last_use = ++use_counter_;
    e.bytes = estimateSheetBytes(sheet);
    cache_[tex_id] = e;
    cache_bytes_ += e.bytes;

    // Dual-limit LRU eviction (slot count + byte budget) for Old 3DS 64MB safety (B-16).
    while ((cache_.size() > max_cache_slots_ || cache_bytes_ > max_cache_bytes_) && cache_.size() > 1) {
        auto oldest = cache_.begin();
        for (auto jt = cache_.begin(); jt != cache_.end(); ++jt) {
            if (jt->second.last_use < oldest->second.last_use) oldest = jt;
        }
        cache_bytes_ = (cache_bytes_ >= oldest->second.bytes) ? (cache_bytes_ - oldest->second.bytes) : 0;
        if (oldest->second.sheet) C2D_SpriteSheetFree(oldest->second.sheet);
        cache_.erase(oldest);
    }
    return sheet;
}

C2D_SpriteSheet Renderer::getOrLoadThumb(uint32_t thumb_id) {
    if (thumb_id == kNoTex || thumb_id >= thumb_manifest_.size() || thumb_manifest_[thumb_id].empty()) return nullptr;
    auto it = thumb_cache_.find(thumb_id);
    if (it != thumb_cache_.end()) { it->second.last_use = ++use_counter_; return it->second.sheet; }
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
    if (cache_.size() <= 8 && cache_bytes_ <= max_cache_bytes_ / 2) return;
    for (auto it = cache_.begin(); it != cache_.end();) {
        bool k = false;
        for (uint32_t id : keep) {
            if (id == it->first) { k = true; break; }
        }
        if (!k) {
            cache_bytes_ = (cache_bytes_ >= it->second.bytes) ? (cache_bytes_ - it->second.bytes) : 0;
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

void Renderer::drawSnow(float eye, bool behind) {
    // 4-Layer 3D Pipeline Layer 2: atmospheric snow spread across far/mid/near depth (-2.4..+3.2 * eye).
    static const float kDepthShift[3] = {3.2f, 0.f, -2.4f};
    for (int g = 0; g < 7; ++g) {
        const SnowGroup& grp = groups_[g];
        if (!grp.active) continue;
        uint32_t tid = namedTexture(grp.tex);
        C2D_SpriteSheet sheet = getOrLoadTexture(tid);
        if (!sheet) continue;
        C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
        float base = static_cast<float>(img.subtex->width);
        for (const auto& p : grp.parts) {
            if ((p.depth == 0) != behind) continue;
            C2D_ImageTint tint;
            C2D_AlphaImageTint(&tint, p.alpha);
            float px = p.size / base;
            float py = grp.streak ? px * 3.0f : px;
            float shift = eye * kDepthShift[p.depth < 3 ? p.depth : 2];
            C2D_DrawImageAt(img, p.x - p.size * 0.5f + shift,
                            p.y - p.size * 0.5f, behind ? 0.12f : 0.60f, &tint, px, py);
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
            out.lines = lines;
            out.size_idx = si;
            out.line_h = text.find("{size=") != std::string::npos ? 20.f : font_.lineHeight(si);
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
// persistent GUI textures (Steam-original art, Stage 2 + 9-Slice engine)
// ---------------------------------------------------------------------------
bool Renderer::loadUiTextures() {
    static const char* paths[GUI_COUNT] = {
        "romfs:/tex/gui_textbox.t3x",
        "romfs:/tex/gui_textboxcg.t3x",
        "romfs:/tex/gui_namebox.t3x",
        "romfs:/tex/gui_main_menu.t3x",
        "romfs:/tex/gui_game_menu.t3x",
        "romfs:/tex/gui_nvl.t3x",
        "romfs:/tex/gui_frame.t3x",
        "romfs:/tex/gui_notify.t3x",
        "romfs:/tex/gui_skip.t3x",
        "romfs:/tex/gui_btn_idle.t3x",
        "romfs:/tex/gui_btn_hover.t3x",
        "romfs:/tex/gui_slot_idle.t3x",
        "romfs:/tex/gui_slot_hover.t3x",
        "romfs:/tex/gui_check.t3x",
        "romfs:/tex/gui_radio.t3x",
        "romfs:/tex/gui_slider_idle.t3x",
        "romfs:/tex/gui_slider_hover.t3x",
        "romfs:/tex/gui_scroll_idle.t3x",
        "romfs:/tex/gui_scroll_hover.t3x",
        "romfs:/tex/gui_zatotitle.t3x",
        "romfs:/tex/gui_ep1.t3x",
        "romfs:/tex/gui_ep2.t3x",
        "romfs:/tex/gui_ep3.t3x",
    };
    for (int i = 0; i < GUI_COUNT; ++i) {
        gui_tex_[i] = C2D_SpriteSheetLoad(paths[i]);
        if (!gui_tex_[i]) printf("[renderer] UI tex missing, fallback: %s\n", paths[i]);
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

static void drawSubImageRegion(const C2D_Image& img,
                               float sx0, float sy0, float sw, float sh,
                               float dx, float dy, float dw, float dh,
                               float depth, const C2D_ImageTint* tint) {
    if (sw <= 0.0f || sh <= 0.0f || dw <= 0.0f || dh <= 0.0f) return;
    const float W = static_cast<float>(img.subtex->width);
    const float H = static_cast<float>(img.subtex->height);
    const float u_span = img.subtex->right - img.subtex->left;
    const float v_span = img.subtex->bottom - img.subtex->top;
    Tex3DS_SubTexture sub;
    sub.width  = static_cast<u16>(std::max(1.0f, sw));
    sub.height = static_cast<u16>(std::max(1.0f, sh));
    sub.left   = img.subtex->left + (sx0 / W) * u_span;
    sub.right  = img.subtex->left + ((sx0 + sw) / W) * u_span;
    sub.top    = img.subtex->top + (sy0 / H) * v_span;
    sub.bottom = img.subtex->top + ((sy0 + sh) / H) * v_span;
    C2D_Image slice = {img.tex, &sub};
    C2D_DrawImageAt(slice, dx, dy, depth, tint, dw / sw, dh / sh);
}

void Renderer::drawNineSlice(int which, float x, float y, float w, float h,
                             float bl, float br, float bt, float bb, float depth, float alpha) {
    if (which < 0 || which >= GUI_COUNT || !gui_tex_[which]) {
        C2D_DrawRectSolid(x, y, depth, w, h, withAlpha(COL_PANEL, alpha));
        drawFrame(x, y, w, h, withAlpha(COL_LINE, alpha), 1.0f, depth + 0.01f);
        return;
    }
    C2D_Image img = C2D_SpriteSheetGetImage(gui_tex_[which], 0);
    if (!img.tex || !img.subtex) return;
    const float sw = static_cast<float>(img.subtex->width);
    const float sh = static_cast<float>(img.subtex->height);
    bl = std::min(bl, std::min(sw * 0.45f, w * 0.45f));
    br = std::min(br, std::min(sw * 0.45f, w * 0.45f));
    bt = std::min(bt, std::min(sh * 0.45f, h * 0.45f));
    bb = std::min(bb, std::min(sh * 0.45f, h * 0.45f));
    const float smw = std::max(1.0f, sw - bl - br);
    const float smh = std::max(1.0f, sh - bt - bb);
    const float dmw = std::max(0.0f, w - bl - br);
    const float dmh = std::max(0.0f, h - bt - bb);
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, std::clamp(alpha, 0.0f, 1.0f));

    drawSubImageRegion(img, 0,       0,       bl,  bt,  x,          y,          bl,  bt,  depth, &tint);
    drawSubImageRegion(img, bl,      0,       smw, bt,  x + bl,     y,          dmw, bt,  depth, &tint);
    drawSubImageRegion(img, sw - br, 0,       br,  bt,  x + w - br, y,          br,  bt,  depth, &tint);
    drawSubImageRegion(img, 0,       bt,      bl,  smh, x,          y + bt,     bl,  dmh, depth, &tint);
    drawSubImageRegion(img, bl,      bt,      smw, smh, x + bl,     y + bt,     dmw, dmh, depth, &tint);
    drawSubImageRegion(img, sw - br, bt,      br,  smh, x + w - br, y + bt,     br,  dmh, depth, &tint);
    drawSubImageRegion(img, 0,       sh - bb, bl,  bb,  x,          y + h - bb, bl,  bb,  depth, &tint);
    drawSubImageRegion(img, bl,      sh - bb, smw, bb,  x + bl,     y + h - bb, dmw, bb,  depth, &tint);
    drawSubImageRegion(img, sw - br, sh - bb, br,  bb,  x + w - br, y + h - bb, br,  bb,  depth, &tint);
}

void Renderer::drawThreeSliceH(int which, float x, float y, float w, float h,
                               float bl, float br, float depth, float alpha) {
    if (which < 0 || which >= GUI_COUNT || !gui_tex_[which]) {
        C2D_DrawRectSolid(x, y, depth, w, h, withAlpha(COL_BTN, alpha));
        drawFrame(x, y, w, h, withAlpha(COL_LINE, alpha), 1.0f, depth + 0.01f);
        return;
    }
    C2D_Image img = C2D_SpriteSheetGetImage(gui_tex_[which], 0);
    if (!img.tex || !img.subtex) return;
    const float sw = static_cast<float>(img.subtex->width);
    const float sh = static_cast<float>(img.subtex->height);
    bl = std::min(bl, std::min(sw * 0.45f, w * 0.45f));
    br = std::min(br, std::min(sw * 0.45f, w * 0.45f));
    const float smw = std::max(1.0f, sw - bl - br);
    const float dmw = std::max(0.0f, w - bl - br);
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, std::clamp(alpha, 0.0f, 1.0f));
    drawSubImageRegion(img, 0,       0, bl,  sh, x,          y, bl,  h, depth, &tint);
    drawSubImageRegion(img, bl,      0, smw, sh, x + bl,     y, dmw, h, depth, &tint);
    drawSubImageRegion(img, sw - br, 0, br,  sh, x + w - br, y, br,  h, depth, &tint);
}

void Renderer::drawAmbientBottomBg(float alpha) {
    if (!drawUiTex(GUI_GAME_MENU, 0, 0, 0.04f, kBotW, kBotH, alpha)) {
        C2D_DrawRectSolid(0, 0, 0.04f, kBotW, kBotH, COL_BG);
    }
}

bool Renderer::drawBtnTex(float /*x*/, float /*y*/, float /*w*/, float /*h*/, bool /*hover*/, float /*depth*/, float /*alpha*/) {
    // gui_btn_idle/hover.png are transparent in the Steam sheet; always use
    // crisp procedural Soviet dark-red/gold/white frames instead.
    return false;
}

// Soft snow overlay for the title/gallery screen: animates group-0 particle positions
// from a time seed WITHOUT mutating the live game snow state.
void Renderer::drawTitleSnow(float eye) {
    static const float kDepthShift[3] = {3.2f, 0.f, -2.4f};
    float t = static_cast<float>(osGetTime() % 1000000ULL) / 1000.0f;
    const SnowGroup& g = groups_[0];
    for (const Particle& p : g.parts) {
        float y = std::fmod(p.y + p.vy * t + 240.0f * 8.0f, 240.0f);
        float x = std::fmod(p.x + p.vx * t + 400.0f * 16.0f, 400.0f);
        if (x < 0.0f) x += 400.0f;
        float tw = 0.65f + 0.35f * std::sin(t * 2.1f + x * 0.35f + y * 0.21f);
        uint8_t a = static_cast<uint8_t>(100.0f * p.alpha * tw + 24.0f);
        float shift = eye * kDepthShift[p.depth < 3 ? p.depth : 2];
        float s = 1.f + p.depth;
        C2D_DrawRectSolid(x + shift, y, 0.42f, s, s, C2D_Color32(230, 226, 216, a));
    }
}

void Renderer::drawButton(float x, float y, float w, float h, const std::string& label, const std::string& sub,
                          bool active, bool enabled, uint32_t action) {
    auto grid = [](float v) { return 4.f * roundf(v / 4.f); };
    x = grid(x);
    y = grid(y);
    w = std::min(grid(w), kBotW - x);
    h = std::min(grid(h), kBotH - y);
    if (enabled) regions_.push_back({x, y, w, h, action});
    // Use clean Soviet film archive hairlines instead of aspect-crushed button textures
    // when button height > 30px; use 3-slice original strip for list rows (h <= 30px).
    if (h <= 30.0f && drawBtnTex(x, y, w, h, active, 0.30f, enabled ? 0.92f : 0.45f)) {
        if (active) {
            C2D_DrawRectSolid(x, y + 2.0f, 0.32f, 3.0f, h - 4.0f, COL_AMBER);
        }
    } else {
        uint32_t fill = active ? COL_BTN_ON : COL_BTN;
        if (!enabled) fill = C2D_Color32(11, 11, 13, 130);
        C2D_DrawRectSolid(x, y, 0.30f, w, h, fill);
        drawFrame(x, y, w, h, active ? COL_AMBER : COL_LINE, active ? 2.f : 1.f, 0.32f);
    }
    int lsi = font_.sizeIndex(14);
    if (font_.measure(label, lsi) > w-4) lsi = font_.sizeIndex(12);
    int ssi = font_.sizeIndex(12);
    uint32_t lc = enabled ? (active ? COL_AMBER : COL_WHITE) : C2D_Color32(58, 56, 52, 200);
    if (sub.empty()) {
        float lh = font_.lineHeight(lsi);
        font_.drawCentered(x + w * 0.5f, y + (h - lh) * 0.5f, lsi, label, lc, 0.35f);
    } else {
        font_.drawCentered(x + w * 0.5f, y + 6.0f, lsi, label, lc, 0.35f);
        font_.drawCentered(x + w * 0.5f, y + h - font_.lineHeight(ssi) - 5.0f, ssi, sub,
                           active ? COL_AMBER : COL_MUTED, 0.35f);
    }
}

// ---------------------------------------------------------------------------
// top screen
// ---------------------------------------------------------------------------
void Renderer::drawScene(const Scene& sc, float alpha, float x_off, float y_off, float eye,
                         float frame_h, LangMode lang_mode, float base_depth) {
    if (alpha <= 0.004f) return;
    const bool framed = (frame_h > 0.0f);
    const float vx = framed ? 8.0f : 0.0f;
    const float vy = framed ? 4.0f : 0.0f;
    const float vw = framed ? 384.0f : kTopW;
    const float vh = framed ? frame_h : kTopH;
    const float bg_shift = roundf(eye * (cinema_ ? 3.2f : 1.8f));

    if (sc.bg_white) {
        C2D_DrawRectSolid(vx + x_off, vy + y_off, base_depth - 0.01f, vw, vh,
                          withAlpha(C2D_Color32(230, 226, 216, 255), alpha));
    }

    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, alpha);
    float depth = base_depth;
    bool far_snow = (&sc == current_scene_);
    int actors = 0;
    for (const auto& l : sc.layers) if (l.actor && !sc.obscured(l)) ++actors;
    for (const Layer& l : sc.layers) {
        depth += 0.02f;
        if (depth > 0.56f) depth = 0.56f;
        if (l.kind == LayerKind::Text || sc.obscured(l)) continue; // text overlays are drawn after scene layers
        C2D_SpriteSheet sheet = getOrLoadTexture(l.tex);
        if (!sheet) continue;
        C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
        float w = static_cast<float>(img.subtex->width);
        float h = static_cast<float>(img.subtex->height);
        const float shake = l.shaking ? roundf(2.f*sinf((osGetTime()%1000)*.025133f)) : 0.f;
        if (l.kind == LayerKind::Full) {
            float sx = (vw + 16.0f) / w;
            float sy = vh / h;
            C2D_DrawImageAt(img, vx + x_off - 8.0f + bg_shift + shake, vy + y_off, depth, &tint, sx, sy);
        } else {
            float cx = (l.pos == 1 ? 100.0f : (l.pos == 2 ? 300.0f : 200.0f)) + x_off;
            if (far_snow) { drawSnow(eye, true); far_snow = false; }
            const bool focus = cinema_ && focus_ && speaker_ && actors > 1 && l.actor;
            const bool speaking = focus && speaker_ == l.actor;
            const float chr_shift = eye * (!cinema_ ? 0.f : speaking ? -1.2f : focus ? -.4f : -.8f);
            C2D_ImageTint actor_tint = tint;
            if (focus && !speaking)
                C2D_PlainImageTint(&actor_tint, C2D_Color32(0,0,0,uint8_t(255*alpha)), .12f);
            float scale = framed ? std::min(1.0f, vh / std::max(1.0f, h)) : 1.0f;
            float dw = w * scale;
            float dh = h * scale;
            C2D_DrawImageAt(img, cx + shake + chr_shift - dw * 0.5f, vy + vh - dh + y_off,
                            depth, &actor_tint, scale, scale);
        }
    }

    if (far_snow) drawSnow(eye, true);

    // Centered Steam-style poetry / title text overlays participate in transitions.
    const float fg = roundf(-eye * (cinema_ ? 3.f : 1.f));
    const float text_depth = std::min(0.58f, base_depth + 0.18f);
    for (const Layer& l : sc.layers) {
        if (l.kind != LayerKind::Text || l.str == kNoTex) continue;
        const StringTable* tbl = (lang_mode == LangMode::ZH_ONLY) ? lines_zh_ : lines_en_;
        if (!tbl) continue;
        const std::string& s = tbl->get(l.str);
        if (s.empty()) continue;
        static const std::vector<int> px = {14, 12};
        TextBlock tb = layoutText(s, kTopW - 36.0f, 12, px);
        TextBlock zb;
        float total_h = tb.height;
        bool draw_zh = false;
        if (lang_mode == LangMode::BILINGUAL && lines_zh_) {
            const std::string& z = lines_zh_->get(l.str);
            if (!z.empty() && z != s) {
                zb = layoutText(z, kTopW - 36.0f, 12, px);
                if (!zb.lines.empty()) {
                    draw_zh = true;
                    total_h += 6.0f + zb.height;
                }
            }
        }
        float y = std::max(10.0f, floorf((kTopH - total_h) * 0.5f)) + y_off;
        const float cx = kTopW * 0.5f + x_off + fg;
        for (const auto& line : tb.lines) {
            font_.drawCentered(cx, y, tb.size_idx, line, withAlpha(COL_WHITE, alpha), text_depth, true);
            y += tb.line_h;
        }
        if (draw_zh) {
            y += 6.0f;
            for (const auto& line : zb.lines) {
                font_.drawCentered(cx, y, zb.size_idx, line, withAlpha(COL_ZH, alpha), text_depth, true);
                y += zb.line_h;
            }
        }
    }
}

const Renderer::DialogueLayoutCache& Renderer::getDialogueLayout(const RenderState& st) {
    const bool peek_active = (st.peek_zh_held || st.peek_zh_toggled);
    const bool show_en = (st.lang_mode != LangMode::ZH_ONLY) || (st.lang_mode == LangMode::ZH_ONLY && peek_active);
    const bool show_zh = (st.lang_mode != LangMode::EN_ONLY) || (st.lang_mode == LangMode::EN_ONLY && peek_active);
    const bool has_portrait = (st.side_tex != kNoTex);
    const float box_w = 384.f;
    const float pad_x = 12.f;
    const float text_w = box_w - 2.0f * pad_x - (has_portrait ? 74.0f : 0.0f);
    const uint32_t en_c = st.reveal_done
        ? static_cast<uint32_t>(utf8CharCount(st.text_en))
        : static_cast<uint32_t>(std::max(0.0f, st.reveal_en_chars));
    const uint32_t zh_c = st.reveal_done
        ? static_cast<uint32_t>(utf8CharCount(st.text_zh))
        : static_cast<uint32_t>(std::max(0.0f, st.reveal_zh_chars));

    if (dlg_cache_.valid &&
        dlg_cache_.page == st.page &&
        dlg_cache_.say_seq == st.say_seq &&
        dlg_cache_.en_chars == en_c &&
        dlg_cache_.zh_chars == zh_c &&
        dlg_cache_.lang_mode == st.lang_mode &&
        dlg_cache_.peek_active == peek_active &&
        dlg_cache_.font_size == st.font_size &&
        dlg_cache_.has_portrait == has_portrait &&
        dlg_cache_.wide_mode == wide_mode_ &&
        dlg_cache_.text_w == text_w) {
        st.pages = dlg_cache_.pages;
        return dlg_cache_;
    }

    dlg_cache_.valid = true;
    dlg_cache_.page = st.page;
    dlg_cache_.say_seq = st.say_seq;
    dlg_cache_.en_chars = en_c;
    dlg_cache_.zh_chars = zh_c;
    dlg_cache_.lang_mode = st.lang_mode;
    dlg_cache_.peek_active = peek_active;
    dlg_cache_.font_size = st.font_size;
    dlg_cache_.has_portrait = has_portrait;
    dlg_cache_.wide_mode = wide_mode_;
    dlg_cache_.text_w = text_w;
    dlg_cache_.en = TextBlock{};
    dlg_cache_.zh = TextBlock{};

    const std::vector<int> px = (st.font_size == 1) ? std::vector<int>{14} : std::vector<int>{12};
    const int max_lines = (show_en && show_zh) ? (st.text_centered ? 4 : 2) : 4;
    const bool shared=show_en && show_zh && !st.text_centered;
    if (show_en) dlg_cache_.en = layoutText(st.text_en, text_w, max_lines, px);
    if (show_zh) dlg_cache_.zh = layoutText(st.text_zh, text_w, max_lines, px);
    if (!st.reveal_done && !st.fast_skip) {
        revealBlock(dlg_cache_.en,en_c,st.text_en);
        revealBlock(dlg_cache_.zh,zh_c,st.text_zh);
    }
    pageText(dlg_cache_.en, dlg_cache_.zh, st.page, max_lines, dlg_cache_.pages, shared);
    st.pages = dlg_cache_.pages;
    dlg_cache_.total_h = dlg_cache_.en.height + dlg_cache_.zh.height +
                         ((dlg_cache_.en.height > 0.0f && dlg_cache_.zh.height > 0.0f) ? 3.0f : 0.0f);
    dlg_cache_.box_h = std::max(76.f, ceilf((dlg_cache_.total_h+24)/4)*4);
    return dlg_cache_;
}

void Renderer::drawGameTop(const RenderState& st, float eye) {
    if (st.poem && st.cinema && lines_en_ && st.poem_text != kNoTex) {
        drawPoem(font_, st.poem, st.poem_seconds, eye, lines_en_->get(st.poem_text), false);
        drawToast(st, eye);
        return;
    }
    // Determine whether Steam-style framed viewport above the dialogue box is active.
    const bool has_dialogue =
        st.window_alpha > 0.01f && !st.hide_ui && !st.nvl_visible && !st.text_centered &&
        st.subtitle_dock == SubtitleDock::TOP_SCREEN &&
        (!st.text_en.empty() || !st.text_zh.empty() ||
         !st.speaker_en.empty() || !st.speaker_zh.empty());

    float frame_h = 0.0f;
    if (has_dialogue) {
        const DialogueLayoutCache& dl = getDialogueLayout(st);
        float box_y = floorf(kTopH - dl.box_h - 4.0f);
        frame_h = std::max(80.0f, box_y - 8.0f);
    }

    float t = (st.trans_dur > 0.0f) ? std::clamp(st.trans_t / st.trans_dur, 0.0f, 1.0f) : 1.0f;
    float e = smooth(t);
    switch (st.trans) {
        case TransType::None:
            drawScene(st.cur, 1.0f, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            break;
        case TransType::Dissolve:
            drawScene(st.prev, 1.0f - e, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            drawScene(st.cur, e, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.34f);
            break;
        case TransType::Fade: {
            bool first = (t < 0.5f);
            drawScene(first ? st.prev : st.cur, 1.0f, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            float k = 1.0f - std::fabs(2.0f * t - 1.0f);
            C2D_DrawRectSolid(0, 0, 0.65f, kTopW, kTopH, C2D_Color32(11, 11, 13, static_cast<uint8_t>(255 * k)));
            break;
        }
        case TransType::Hold:
            drawScene(st.cur, 1.0f, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            break;
        case TransType::Punch: {
            float p = std::clamp(t, 0.0f, 1.0f);
            float off = std::sin(p * 42.0f) * (1.0f - p) * 7.0f;
            if (st.trans_h) drawScene(st.cur, 1.0f, off, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            else            drawScene(st.cur, 1.0f, 0.0f, off, eye, frame_h, st.lang_mode, 0.10f);
            break;
        }
        case TransType::SlideInRight:
            drawScene(st.prev, 1.0f, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            drawScene(st.cur, 1.0f, (1.0f - e) * kTopW, 0.0f, eye, frame_h, st.lang_mode, 0.34f);
            break;
        case TransType::SlideInLeft:
            drawScene(st.prev, 1.0f, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            drawScene(st.cur, 1.0f, -(1.0f - e) * kTopW, 0.0f, eye, frame_h, st.lang_mode, 0.34f);
            break;
        case TransType::SlideOutLeft:
            drawScene(st.cur, 1.0f, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            drawScene(st.prev, 1.0f, -e * kTopW, 0.0f, eye, frame_h, st.lang_mode, 0.34f);
            break;
        case TransType::SlideOutRight:
            drawScene(st.cur, 1.0f, 0.0f, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            drawScene(st.prev, 1.0f, e * kTopW, 0.0f, eye, frame_h, st.lang_mode, 0.34f);
            break;
        case TransType::PushLeft:
            drawScene(st.prev, 1.0f, -e * kTopW, 0.0f, eye, frame_h, st.lang_mode, 0.10f);
            drawScene(st.cur, 1.0f, (1.0f - e) * kTopW, 0.0f, eye, frame_h, st.lang_mode, 0.34f);
            break;
    }

    if (frame_h > 0.0f) {
        // Matte black border bars + crisp 1px Steam white viewport frame
        C2D_DrawRectSolid(0.0f, 0.0f, 0.76f, kTopW, 4.0f, COL_BG);
        C2D_DrawRectSolid(0.0f, 4.0f + frame_h, 0.76f, kTopW, kTopH - (4.0f + frame_h), COL_BG);
        C2D_DrawRectSolid(0.0f, 0.0f, 0.76f, 8.0f, kTopH, COL_BG);
        C2D_DrawRectSolid(392.0f, 0.0f, 0.76f, 8.0f, kTopH, COL_BG);
        drawFrame(8.0f, 4.0f, 384.0f, frame_h, C2D_Color32(230, 226, 216, 255), 1.0f, 0.77f);
    }

    drawSnow(eye);
    if (st.cinema && st.vignette) {
        // At the corners two 7% bands overlap, giving about 14% falloff.
        for (int i = 0; i < 8; ++i) {
            auto shade = withAlpha(COL_BG, .072f * (8-i)/8.f);
            for (int x : {i*4,396-i*4}) C2D_DrawRectSolid(x,0,.64f,4,240,shade);
            for (int y : {i*4,236-i*4}) C2D_DrawRectSolid(0,y,.64f,400,4,shade);
        }
    }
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
    const float fg = roundf(-eye * 2.2f);
    font_.draw(14.0f + fg, 10.0f, si, tbl->get(st.date_str), COL_WHITE, 0.70f, true);
}

void Renderer::drawToast(const RenderState& st, float eye) {
    if (st.toast_timer <= 0.0f || st.toast_msg.empty()) return;
    int si = font_.sizeIndex(12);
    const float fg = roundf(-eye * 2.2f);
    float w = std::max(72.0f, font_.measure(st.toast_msg, si) + 20.0f);
    float x = kTopW - w - 8.0f + fg;
    if (gui_tex_[GUI_NOTIFY]) {
        drawThreeSliceH(GUI_NOTIFY, x, 8.0f, w, 20.0f, 12.0f, 12.0f, 0.90f, 0.94f);
    } else {
        C2D_DrawRectSolid(x, 8.0f, 0.90f, w, 20.0f, C2D_Color32(11, 11, 13, 224));
        drawFrame(x, 8.0f, w, 20.0f, COL_AMBER, 1.0f, 0.91f);
    }
    font_.drawCentered(x + w * 0.5f, 11.0f, si, st.toast_msg, COL_AMBER, 0.92f);
}

void Renderer::drawTextBox(const RenderState& st, float eye) {
    float alpha = st.window_alpha;
    if (alpha <= 0.01f) return;
    if (st.text_en.empty() && st.text_zh.empty() &&
        st.speaker_en.empty() && st.speaker_zh.empty()) {
        return;
    }
    // Gentle unified 3D pop-out for the entire Steam dialogue assembly (zero crosstalk).
    const float fg = roundf(-eye * (cinema_ ? 3.f : 1.f));
    const bool has_portrait = (st.side_tex != kNoTex);
    const float box_x = 8.f, box_w = 384.f;
    const float near_shift = roundf(-eye * (cinema_ ? 3.4f : 1.f));
    const float pad_x = 12.f;
    const float text_x = box_x + pad_x;
    const DialogueLayoutCache& dl = getDialogueLayout(st);
    const TextBlock& en = dl.en;
    const TextBlock& zh = dl.zh;
    float total = dl.total_h;
    const float footer = st.pages > 1 ? 12.f : 0.f;
    float box_h = dl.box_h + footer;
    float box_y = floorf(kTopH - box_h - 4.0f);

    // Steam Ren'Py `centered "..."`: render vertically & horizontally centered on screen
    // with no charcoal dialogue box or white border.
    if (st.text_centered && !has_portrait && st.speaker_en.empty() && st.speaker_zh.empty()) {
        const float center_x = kTopW * 0.5f + fg;
        float y = floorf((kTopH - total) * 0.5f);
        for (const auto& line : en.lines) {
            font_.drawCentered(center_x, y, en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.85f, true);
            y += en.line_h;
        }
        if (en.height > 0.0f && zh.height > 0.0f) y += 3.0f;
        for (const auto& line : zh.lines) {
            font_.drawCentered(center_x, y, zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.85f, true);
            y += zh.line_h;
        }
        drawPageBadge(st, 370 + fg, 218);
        if (st.waiting && st.reveal_done) {
            float pulse = 0.45f + 0.55f * std::fabs(std::sin(static_cast<float>(osGetTime() % 10000ULL) * 0.00157f));
            float tx = kTopW - 20.0f + fg;
            float ty = kTopH - 16.0f;
            uint32_t tri_col = withAlpha(COL_WHITE, alpha * pulse);
            C2D_DrawTriangle(tx, ty, tri_col, tx + 7.0f, ty, tri_col, tx + 4.0f, ty + 5.0f, tri_col, 0.86f);
        }
        return;
    }

    // Steam 1:1 deep charcoal-black dialogue box + crisp 1px white border
    if (st.cinema) C2D_DrawRectSolid(box_x + fg, box_y+4, .77f, box_w, box_h, withAlpha(COL_BG, .52f*alpha));
    const uint32_t frame_col = withAlpha(C2D_Color32(230, 226, 216, 255), alpha);
    C2D_DrawRectSolid(box_x + fg, box_y, 0.79f, box_w, box_h,
                      withAlpha(C2D_Color32(11, 11, 13, 242), alpha));
    drawFrame(box_x + fg, box_y, box_w, box_h, frame_col, 1.0f, 0.81f);

    // Right-side Steam double-lined portrait box (64x64) when Asya side expression is active
    if (has_portrait) {
        const float port_sz = 64.0f;
        const float px = box_x + box_w - port_sz - 8.0f + near_shift;
        const float py = box_y + floorf((box_h - port_sz) * 0.5f);
        C2D_DrawRectSolid(px, py, 0.80f, port_sz, port_sz, withAlpha(C2D_Color32(11, 11, 13, 255), alpha));
        drawFrame(px, py, port_sz, port_sz, frame_col, 1.0f, 0.83f);
        drawFrame(px + 3.0f, py + 3.0f, port_sz - 6.0f, port_sz - 6.0f, frame_col, 1.0f, 0.83f);
        C2D_SpriteSheet psheet = getOrLoadTexture(st.side_tex);
        if (psheet) {
            C2D_Image pimg = C2D_SpriteSheetGetImage(psheet, 0);
            C2D_ImageTint ptint;
            C2D_AlphaImageTint(&ptint, alpha);
            const float inner = port_sz - 8.0f;
            C2D_DrawImageAt(pimg, px + 4.0f, py + 4.0f, 0.82f, &ptint,
                            inner / pimg.subtex->width, inner / pimg.subtex->height);
        }
    }

    const std::string& spk = speakerName(st.speaker_en, st.speaker_zh, st.lang_mode);
    if (!spk.empty()) {
        int nsi = font_.sizeIndex(14);
        float name_w = font_.measure(spk, nsi);
        float nh = 20.0f;
        float nx = box_x + 12.0f;
        float nw = std::clamp(ceilf((name_w + 20.f)/4)*4, 64.f, 348.f);
        float ny = roundf(box_y - nh);
        C2D_DrawRectSolid(nx + near_shift, ny, 0.82f, nw, nh,
                          withAlpha(C2D_Color32(11, 11, 13, 248), alpha));
        drawFrame(nx + near_shift, ny, nw, nh, frame_col, 1.0f, 0.84f);
        font_.drawCentered(nx + nw * 0.5f + near_shift, floorf(ny + 2.0f), nsi, spk,
                           withAlpha(COL_WHITE, alpha), 0.85f);
    }

    const float pad_y = floorf(std::max(10.0f, (box_h - footer - total) * 0.5f));
    float y = box_y + pad_y;
    const float center_x = box_x + (box_w - (has_portrait ? 74.0f : 0.0f)) * 0.5f + fg;
    for (const auto& line : en.lines) {
        if (st.text_centered) font_.drawCentered(center_x, y, en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.85f, false);
        else font_.draw(text_x + fg, y, en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.85f, false);
        y += en.line_h;
    }
    if (en.height > 0.0f && zh.height > 0.0f) y += 3.0f;
    for (const auto& line : zh.lines) {
        if (st.text_centered) font_.drawCentered(center_x, y, zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.85f, false);
        else font_.draw(text_x + fg, y, zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.85f, false);
        y += zh.line_h;
    }

    drawPageBadge(st, box_x + box_w + fg - (has_portrait ? 96 : 26), box_y + box_h - 15);
    if (st.waiting && st.reveal_done) {
        float pulse = 0.45f + 0.55f * std::fabs(std::sin(static_cast<float>(osGetTime() % 10000ULL) * 0.00157f));
        float tx = box_x + box_w - (has_portrait ? 84.0f : 16.0f) + fg;
        float ty = box_y + box_h - 11.0f;
        uint32_t tri_col = withAlpha(COL_WHITE, alpha * pulse);
        C2D_DrawTriangle(tx, ty, tri_col, tx + 7.0f, ty, tri_col, tx + 4.0f, ty + 5.0f, tri_col, 0.86f);
    }
}

void Renderer::drawNvl(const RenderState& st, float eye) {
    float alpha = st.nvl_alpha;
    if (alpha <= 0.01f) return;
    const float fg = roundf(-eye * 2.2f);
    if (!drawUiTex(GUI_NVL, -8.0f + fg, 0, 0.70f, kTopW + 16.0f, kTopH, alpha))
        C2D_DrawRectSolid(-8.0f + fg, 0, 0.70f, kTopW + 16.0f, kTopH, withAlpha(C2D_Color32(11, 11, 13, 212), alpha));

    const bool peek_active = (st.peek_zh_held || st.peek_zh_toggled);
    bool show_en = (st.lang_mode != LangMode::ZH_ONLY) || (st.lang_mode == LangMode::ZH_ONLY && peek_active);
    bool show_zh = (st.lang_mode != LangMode::EN_ONLY) || (st.lang_mode == LangMode::EN_ONLY && peek_active);
    const std::vector<int> en_px = (st.font_size == 1) ? std::vector<int>{14} : std::vector<int>{12};
    const std::vector<int> zh_px = (st.font_size == 1) ? std::vector<int>{14} : std::vector<int>{12};
    const int max_lines_per_entry = (show_en && show_zh) ? 5 : 8;

    bool has_spk = false;
    for (const auto& ln : st.nvl_lines) {
        const std::string& spk = speakerName(ln.speaker_en, ln.speaker_zh, st.lang_mode);
        if (!spk.empty()) { has_spk = true; break; }
    }

    const float name_w = has_spk ? 84.0f : 0.0f;
    const float text_x = has_spk ? (name_w + 12.0f) : 22.0f;
    const float text_w = has_spk ? (kTopW - text_x - 14.0f) : (kTopW - 44.0f);
    const float center_x = kTopW * 0.5f + fg;

    struct NvlItem {
        std::string spk;
        TextBlock en;
        TextBlock zh;
        float h = 0.0f;
    };
    const float max_total_h = kTopH - 28.0f;
    std::vector<NvlItem> items;
    float total_h = 0.0f;
    for (int i = static_cast<int>(st.nvl_lines.size()) - 1; i >= 0; --i) {
        const NvlLine& ln = st.nvl_lines[i];
        NvlItem it;
        it.spk = speakerName(ln.speaker_en, ln.speaker_zh, st.lang_mode);
        if (show_en) it.en = layoutText(ln.text_en, text_w, max_lines_per_entry, en_px);
        if (show_zh) it.zh = layoutText(ln.text_zh, text_w, max_lines_per_entry, zh_px);
        if (i == int(st.nvl_lines.size())-1) pageText(it.en, it.zh, st.page, max_lines_per_entry, st.pages);
        it.h = it.en.height + it.zh.height + ((it.en.height > 0.0f && it.zh.height > 0.0f) ? 2.0f : 0.0f);
        float gap = items.empty() ? 0.0f : 8.0f;
        if (!items.empty() && total_h + gap + it.h > max_total_h) break;
        total_h += gap + it.h;
        items.push_back(std::move(it));
    }
    std::reverse(items.begin(), items.end());

    // Vertically & horizontally center NVL monologues on screen (matching Steam Z.A.T.O.
    // black-screen centered presentation instead of anchoring at the bottom-right corner).
    float y = floorf(std::max(14.0f, (kTopH - total_h) * 0.5f));
    for (const auto& it : items) {
        if (has_spk && !it.spk.empty()) {
            int nsi = font_.sizeIndex(12);
            font_.drawRight(name_w + fg, y, nsi, it.spk, withAlpha(COL_AMBER, alpha), 0.75f);
        }
        float yy = y;
        for (const auto& line : it.en.lines) {
            if (!has_spk) font_.drawCentered(center_x, yy, it.en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.75f, true);
            else font_.draw(text_x + fg, yy, it.en.size_idx, line, withAlpha(COL_WHITE, alpha), 0.75f, true);
            yy += it.en.line_h;
        }
        if (it.en.height > 0.0f && it.zh.height > 0.0f) yy += 2.0f;
        for (const auto& line : it.zh.lines) {
            if (!has_spk) font_.drawCentered(center_x, yy, it.zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.75f, true);
            else font_.draw(text_x + fg, yy, it.zh.size_idx, line, withAlpha(COL_ZH, alpha), 0.75f, true);
            yy += it.zh.line_h;
        }
        y += it.h + 8.0f;
    }
    drawPageBadge(st, 388 + fg, 220);
}

void Renderer::drawTitleTop(const UiState& ui_state, const RenderState& st, float eye) {
    const float bg_shift = roundf(eye * 3.2f);
    const float fg = roundf(-eye * 3.f);
    const float bg_x = -8.0f + bg_shift;
    const float bg_w = kTopW + 16.0f;
    if (!drawUiTex(GUI_MAIN_MENU, bg_x, 0, 0.10f, bg_w, kTopH, 1.0f)) {
        uint32_t tid = namedTexture("main_menu");
        C2D_SpriteSheet sheet = (tid != kNoTex) ? getOrLoadTexture(tid) : nullptr;
        if (sheet) {
            C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
            C2D_DrawImageAt(img, bg_x, 0, 0.10f, nullptr, bg_w / img.subtex->width, kTopH / img.subtex->height);
        } else {
            C2D_DrawRectSolid(0, 0, 0.10f, kTopW, kTopH, COL_BG);
        }
    }

    if (st.cleared) {
        C2D_DrawRectSolid(0,0,.32f,400,240,withAlpha(COL_BG,.62f));
        font_.drawRight(380 + fg,208,font_.sizeIndex(12),"28.12.1986",COL_MUTED,.54f);
    }
    if (st.cinema) {
        drawTitleSnow(eye);
        // Fade into the printed left margin without covering the portrait.
        for (int i=0; i<40; ++i)
            C2D_DrawRectSolid(4*i,0,.44f,4,240,withAlpha(COL_BG,.76f*(40-i)/40.f));
        drawUiTex(GUI_ZATOTITLE, 16+fg, 20, .48f, 144, 28, smooth(std::min(title_age_/.45f,1.f)));
    }
    static const int items[7] = {UI_TITLE_START, UI_TITLE_CONTINUE, UI_TITLE_LOAD, UI_TITLE_GALLERY,
                                 UI_TITLE_SETTINGS, UI_TITLE_CREDITS, UI_TITLE_EXIT};
    int si = font_.sizeIndex(14);
    for (int i = 0; i < kTitleItemCount; ++i) {
        const float y = 68 + 24*i;
        bool selected = ui_state.title_cursor == i;
        float a = st.cinema ? smooth(std::clamp((title_age_-.035f*i)/.22f,0.f,1.f)) : 1.f;
        font_.draw(28+fg, y, si, ui(items[i], st.lang_mode),
                   withAlpha(selected ? COL_AMBER : COL_WHITE, a*(i == 1 && !ui_state.has_save ? .32f : selected ? 1.f : .79f)), .55f, true);
    }
    C2D_DrawRectSolid(16+fg, roundf(72+24*cursor_), .53f, 4, 8, COL_AMBER);
    drawToast(st, eye);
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

void Renderer::drawFirstLangTop(const UiState& ui_state, float eye) {
    const float bg_shift = eye * 3.5f;
    const float fg = roundf(-eye * 2.2f);
    if (!drawUiTex(GUI_MAIN_MENU, -8.0f + bg_shift, 0, 0.10f, kTopW + 16.0f, kTopH, 0.42f)) {
        C2D_DrawRectSolid(0, 0, 0.10f, kTopW, kTopH, COL_BG);
    }
    drawTitleSnow(eye);

    const LangMode preview = static_cast<LangMode>(std::clamp(ui_state.first_lang_cursor, 0, 2));
    const std::string& en_s = ui(UI_FIRST_LANG_SAMPLE, LangMode::EN_ONLY);
    const std::string& zh_s = ui(UI_FIRST_LANG_SAMPLE, LangMode::ZH_ONLY);

    const float bx = 22.0f + fg, bw = kTopW - 44.0f, bh = 86.0f, by = 132.0f;
    C2D_DrawRectSolid(bx, by, 0.78f, bw, bh, C2D_Color32(11, 11, 13, 200));
    drawNineSlice(GUI_TEXTBOX, bx, by, bw, bh, 16.0f, 16.0f, 12.0f, 12.0f, 0.80f, 0.96f);

    int si14 = font_.sizeIndex(14);
    int si12 = font_.sizeIndex(12);
    float ty = by + 18.0f;
    if (preview != LangMode::ZH_ONLY) {
        font_.drawCentered(kTopW * 0.5f + fg, ty, si14, en_s, COL_WHITE, 0.85f, true);
        ty += font_.lineHeight(si14) + 6.0f;
    }
    if (preview != LangMode::EN_ONLY) {
        font_.drawCentered(kTopW * 0.5f + fg, ty, si14, zh_s, COL_ZH, 0.85f, true);
    }
    font_.drawCentered(kTopW * 0.5f + fg, 46.0f, si12, "VORKUTA-5 // ARCHIVE TERMINAL", COL_AMBER, 0.80f, true);
}

void Renderer::drawTop(C3D_RenderTarget* target, const RenderState& st, const UiState& ui_state,
                       const GalleryData* gallery, float eye) {
    font_.setWideMode(wide_mode_);
    C2D_TargetClear(target, COL_BG);
    C2D_SceneBegin(target);
    if (st.preview_style >= 0) {
        const int si = font_.sizeIndex(14);
        const int styles[] = {UI_STYLE_RADIO, UI_STYLE_GRID, UI_STYLE_ARCHIVE};
        font_.drawCentered(200,78,si,ui(styles[st.preview_style],st.lang_mode),COL_AMBER,.4f);
        font_.drawCentered(200,110,si,"<   >      " + ui(UI_STYLE_APPLY,st.lang_mode) + "      " + ui(UI_BACK,st.lang_mode),COL_WHITE,.4f);
        if (st.poem || st.subtitle_dock == SubtitleDock::BOTTOM_SCREEN)
            font_.drawCentered(200,144,font_.sizeIndex(12),ui(st.poem ? UI_STYLE_HINT : UI_STYLE_DOCK,st.lang_mode),COL_MUTED,.4f);
        return;
    }
    const float img_shift = eye * 3.5f;
    const float img_x = -8.0f + img_shift;
    const float img_w = kTopW + 16.0f;
    switch (ui_state.mode) {
        case AppMode::Splash:
            drawSplashTop(ui_state, eye);
            break;
        case AppMode::FirstLangSetup:
            drawFirstLangTop(ui_state, eye);
            break;
        case AppMode::Title:
            drawTitleTop(ui_state, st, eye);
            break;
        case AppMode::Gallery: {
            uint32_t tid = ui_state.gallery_locked ? kNoTex : ui_state.gallery_tex;
            C2D_SpriteSheet sheet = getOrLoadTexture(tid);
            if (sheet) {
                C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                float w = img_w * ui_state.zoom, h = kTopH * ui_state.zoom;
                C2D_DrawImageAt(img, roundf((400-w)/2+img_shift+ui_state.pan_x), roundf((240-h)/2+ui_state.pan_y),
                                .1f,nullptr,w/img.subtex->width,h/img.subtex->height);
            } else if (ui_state.gallery_locked) {
                C2D_SpriteSheet lk = getOrLoadTexture(namedTexture("cglocked"));
                if (lk) {
                    C2D_Image img = C2D_SpriteSheetGetImage(lk, 0);
                    float s = std::min(kTopW / img.subtex->width, kTopH / img.subtex->height);
                    C2D_DrawImageAt(img, (kTopW - img.subtex->width * s) * 0.5f + img_shift,
                                    (kTopH - img.subtex->height * s) * 0.5f, 0.10f, nullptr, s, s);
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
                C2D_DrawImageAt(img, img_x, 0, 0.10f, nullptr, img_w / img.subtex->width, kTopH / img.subtex->height);
            }
            drawToast(st, eye);
            break;
        }
        case AppMode::Movie:
            if (st.video_player && st.video_player->isPlaying()) {
                st.video_player->draw(1.0f);
                if (st.op_sub_mode != 4)
                    subtitles_.draw(font_, st.video_player->elapsedMs(),
                        st.movieLanguage());
            } else {
                font_.drawCentered(kTopW * 0.5f, 100.0f, font_.sizeIndex(14), ui(UI_CUTSCENE, st.lang_mode), COL_MUTED, 0.5f);
                font_.drawCentered(kTopW * 0.5f, 126.0f, font_.sizeIndex(12), ui(UI_PRESS_A, st.lang_mode), COL_MUTED, 0.5f);
            }
            break;
        case AppMode::Game:
        default:
            if (st.show_menu && st.menu_tab == MenuTab::GALLERY) {
                const size_t index = static_cast<size_t>(st.gallery_index);
                bool unlocked = gallery && index < gallery->unlocked.size() && gallery->unlocked[index];
                C2D_SpriteSheet sheet = getOrLoadTexture(unlocked ? st.gallery_tex_id : namedTexture("cglocked"));
                if (sheet) {
                    C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                    C2D_DrawImageAt(img, img_x, 0, 0.10f, nullptr, img_w / img.subtex->width, kTopH / img.subtex->height);
                    drawTitleSnow(eye);
                }
            } else {
                drawGameTop(st, eye);
                if (st.hard_pause_skip_hint) {
                    const std::string& hint = ui(UI_INTRO_SKIP_HINT, st.lang_mode);
                    const int si = font_.sizeIndex(12);
                    const float tw = font_.measure(hint, si);
                    const float bx = kTopW - tw - 18.0f - eye * 2.2f;
                    const float by = kTopH - 22.0f;
                    if (gui_tex_[GUI_SKIP]) {
                        drawThreeSliceH(GUI_SKIP, bx, by, tw + 14.0f, 16.0f, 10.0f, 10.0f, 0.88f, 0.92f);
                    } else {
                        C2D_DrawRectSolid(bx, by, 0.88f, tw + 14.0f, 16.0f, C2D_Color32(11, 11, 13, 195));
                    }
                    font_.draw(bx + 7.0f, by + 2.0f, si, hint, COL_AMBER, 0.90f);
                }
            }
            break;
    }
    if (fade_ > 0) C2D_DrawRectSolid(0,0,.99f,400,240,withAlpha(COL_BG,fade_));
    (void)gallery;
}

// ---------------------------------------------------------------------------
// bottom screen
// ---------------------------------------------------------------------------
void Renderer::drawHeader(const RenderState& st) {
    // Compact Soviet archive header (y = 0..17) leaving y = 19..37 for persistent tab bar.
    C2D_DrawRectSolid(0, 0, 0.20f, kBotW, 17.0f, C2D_Color32(11, 11, 13, 240));
    C2D_DrawRectSolid(0, 17.0f, 0.22f, kBotW, 1.0f, COL_LINE);
    int si = font_.sizeIndex(12);
    const std::string& ch = st.current_chapter.empty() ? ui(UI_STATUS_STORY, st.lang_mode) : st.current_chapter;
    font_.draw(8.0f, 2.0f, si, ch, COL_WHITE, 0.30f);
    const char* lang = (st.lang_mode == LangMode::EN_ONLY) ? "EN"
                     : (st.lang_mode == LangMode::BILINGUAL ? "EN / ZH" : "ZH");
    font_.drawRight(kBotW - 8.0f, 2.0f, si, lang, COL_AMBER, 0.30f);
}

void Renderer::drawFooter(const std::string& hint) {
    int si = font_.sizeIndex(12);
    font_.drawCentered(kBotW * 0.5f, kBotH - font_.lineHeight(si) - 4.0f, si, hint, COL_MUTED, 0.30f);
}

void Renderer::drawClassicBottom(const RenderState& st) {
    // Soviet archive. Keep the original seal and frame.
    drawHeader(st);
    const int si12 = font_.sizeIndex(12);
    const int si14 = font_.sizeIndex(14);

    // Central CRT archive frame
    const float fx = 14.0f, fy = 34.0f, fw = kBotW - 28.0f, fh = 158.0f;
    C2D_DrawRectSolid(fx, fy, 0.22f, fw, fh, C2D_Color32(12, 12, 15, 200));
    drawNineSlice(GUI_FRAME, fx, fy, fw, fh, 14.0f, 14.0f, 12.0f, 12.0f, 0.24f, 0.85f);
    regions_.push_back({fx, fy, fw, fh, TA_NEXT});

    // Episode seal (luminance-keyed ep1/ep2/ep3)
    int ep_slot = GUI_EP1;
    if (st.current_chapter.find("ep2") != std::string::npos) ep_slot = GUI_EP2;
    else if (st.current_chapter.find("ep3") != std::string::npos) ep_slot = GUI_EP3;
    if (gui_tex_[ep_slot]) {
        C2D_Image ep = C2D_SpriteSheetGetImage(gui_tex_[ep_slot], 0);
        float s = std::min(140.0f / ep.subtex->width, 44.0f / ep.subtex->height);
        C2D_DrawImageAt(ep, (kBotW - ep.subtex->width * s) * 0.5f, fy + 14.0f, 0.28f, nullptr, s, s);
    } else {
        font_.drawCentered(kBotW * 0.5f, fy + 26.0f, si14,
                           st.current_chapter.empty() ? "VORKUTA-5" : st.current_chapter,
                           COL_AMBER, 0.28f);
    }

    char date[24] = "1986";
    if (st.date_str < 7) snprintf(date,sizeof(date),"%02u.12.1986",unsigned(st.date_str+19));
    font_.drawCentered(160,fy+70,si14,date,COL_WHITE,.3f);
    float fraction = std::clamp(st.progress,0.f,1.f);
    C2D_DrawRectSolid(48,fy+104,.27f,224,1,COL_LINE);
    if (fraction > 0) C2D_DrawRectSolid(48,fy+104,.28f,roundf(224*fraction),1,COL_AMBER);
    char status[48];
    snprintf(status,sizeof(status),"%s    %d%%",st.fast_skip ? ">>" : st.auto_play ? "AUTO" : "A  >",int(100*fraction));
    font_.drawCentered(160,fy+120,si12,status,COL_AMBER,.3f);

    // Bottom 34px single-row 6-action film dock (also ensures Old 3DS/2DS ZL/ZR parity)
    struct DockBtn { int label; const char* key; uint32_t action; bool active; };
    const DockBtn dock[6] = {
        {UI_BTN_LANG,  "L",   TA_LANG,  false},
        {UI_DOCK_BOT_BTN, "SEL", TA_DOCK, false},
        {UI_BTN_QSAVE, "ZL",  TA_QSAVE, false},
        {UI_BTN_QLOAD, "ZR",  TA_QLOAD, false},
        {UI_BTN_LOG,   "X",   TA_LOG,   false},
        {UI_BTN_MENU,  "STA", TA_MENU,  false},
    };
    C2D_DrawRectSolid(0.0f, 200.0f, 0.26f, kBotW, 40.0f, C2D_Color32(10, 10, 12, 232));
    C2D_DrawRectSolid(0.0f, 200.0f, 0.27f, kBotW, 1.0f, COL_LINE);
    const float bw = 50.0f, gap = 2.0f, sx = 5.0f;
    for (int i = 0; i < 6; ++i) {
        float bx = sx + i * (bw + gap);
        const bool enabled = dock[i].action != TA_QLOAD || st.slot_exists[0];
        if (enabled) regions_.push_back({bx, 204.0f, bw, 32.0f, dock[i].action});
        C2D_DrawRectSolid(bx, 204.0f, 0.28f, bw, 32.0f, COL_BTN);
        drawFrame(bx, 204.0f, bw, 32.0f, dock[i].active ? COL_AMBER : COL_LINE, 1.0f, 0.29f);
        font_.drawCentered(bx + bw * 0.5f, 207.0f, si12, ui(dock[i].label, st.lang_mode), enabled ? COL_WHITE : COL_MUTED, 0.30f);
        font_.drawCentered(bx + bw * 0.5f, 221.0f, si12, dock[i].key, enabled ? COL_AMBER : COL_MUTED, 0.30f);
    }
}

static std::string trackLabel(const std::string& path) {
    if (path.empty()) return "—";
    std::string name=path.substr(path.find_last_of('/')+1);
    auto dot=name.rfind('.');
    if (dot!=std::string::npos) name.resize(dot);
    if (name.size()>=4 && (name.compare(name.size()-4,4,"_mp3")==0 ||
                           name.compare(name.size()-4,4,"_ogg")==0)) name.resize(name.size()-4);
    std::replace(name.begin(),name.end(),'_',' ');
    return name;
}

void Renderer::drawArchiveBottom(const RenderState& st) {
    int si = font_.sizeIndex(12);
    const bool disturbed = st.cinema && ((st.snow_mask & 12) || st.jammed ||
                                           st.tape.find("/signal_") != std::string::npos);
    const auto accent = disturbed ? COL_ACCENT : COL_AMBER;
    const float drift = disturbed ? 3.f*sinf((osGetTime()%60000)*.00157f) : 0.f;
    const int large = font_.sizeIndex(14);
    char buf[64];
    drawHeader(st);
    // Shortwave receiver. Each major division represents 5 kHz.
    C2D_DrawRectSolid(12,32,.21f,296,120,C2D_Color32(24,24,23,255));
    drawFrame(12,32,296,120,COL_LINE,1,.24f);
    font_.draw(24,42,si,"SW  /  VORKUTA-5",COL_MUTED,.32f);
    snprintf(buf,sizeof(buf),"%.1f kHz",4625.f+drift);
    font_.drawRight(296,40,large,buf,accent,.32f);
    for (int i=0;i<=50;++i) {
        const float x=35.f+i*5.f;
        C2D_DrawRectSolid(x,64,.31f,1,i%5?5:11,i%5?COL_LINE:COL_MUTED);
        if (i%10==0) {
            snprintf(buf,sizeof(buf),"%d",4600+i);
            font_.drawCentered(x,78,si,buf,COL_MUTED,.32f);
        }
    }
    C2D_DrawRectSolid(159+drift*5,60,.35f,2,36,accent);
    C2D_DrawRectSolid(24,100,.3f,272,1,COL_LINE);
    std::string name=trackLabel(st.tape);
    if (font_.measure(name,large)>171) {
        while (!name.empty() && font_.measure(name+"...",large)>171)
            name=utf8Prefix(name,utf8CharCount(name)-1);
        name+="...";
    }
    font_.draw(24,110,large,name,COL_WHITE,.35f);
    font_.draw(24,131,si,st.auto_play?"AUTO   /   BGM":"BGM",COL_MUTED,.35f);
    for (int i=0;i<5;++i) {
        float h=8+5*i;
        C2D_DrawRectSolid(214+17*i,139-h,.32f,12,h,meter_>.015f+i*.2f?accent:COL_LINE);
    }
    const float fraction=std::clamp(st.progress,0.f,1.f);
    C2D_DrawRectSolid(14,160,.3f,292,2,COL_LINE);
    if (fraction>0) C2D_DrawRectSolid(14,160,.32f,roundf(292*fraction),2,accent);
    drawButton(12,172,92,40,ui(UI_BTN_LANG,st.lang_mode),"[L]",false,true,TA_LANG);
    drawButton(112,172,96,40,ui(UI_BTN_LOG,st.lang_mode),"[X]",false,true,TA_LOG);
    drawButton(216,172,92,40,ui(UI_BTN_MENU,st.lang_mode),"[START]",false,true,TA_MENU);
    if (st.date_str<7) snprintf(buf,sizeof(buf),"%02u.12.1986",unsigned(st.date_str+19));
    else snprintf(buf,sizeof(buf),"1986");
    font_.draw(14,219,si,buf,COL_MUTED,.3f);
    snprintf(buf,sizeof(buf),"%d%%",int(fraction*100));
    font_.drawRight(306,219,si,buf,COL_WHITE,.3f);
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
        float x = 12.0f + static_cast<float>(i % 3) * 100.0f;
        float y = 36.0f + static_cast<float>(i / 3) * 56.0f;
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
        const char* keys[] = {"L","SEL","R","ZL","ZR","Y","X","B","START"};
        if (i >= 2) sub = i == 5 && active ? ui(UI_STATUS_ON,st.lang_mode) : keys[i];
        const bool enabled = i != 4 || st.slot_exists[0];
        if (enabled) regions_.push_back({x,y,96,48,btns[i].action});
        drawFrame(x,y,96,48,active ? COL_AMBER : COL_LINE,1,.32f);
        font_.draw(x+8,y+6,font_.sizeIndex(14),ui(btns[i].label,st.lang_mode),
                   enabled ? COL_WHITE : COL_MUTED,.35f);
        font_.draw(x+8,y+26,font_.sizeIndex(12),sub,active ? COL_AMBER : COL_MUTED,.35f);
    }
    drawFooter(ui(UI_HINT_GAME, st.lang_mode));
}

void Renderer::drawReader(const RenderState& st) {
    // Pure Dual-Screen Archive Reader (B-14 fixed: includes QSave & QLoad on bottom bar).
    C2D_DrawRectSolid(0, 0, 0.20f, kBotW, 20.0f, C2D_Color32(11, 11, 13, 240));
    C2D_DrawRectSolid(0, 19.0f, 0.22f, kBotW, 1.0f, COL_LINE);
    const int si12 = font_.sizeIndex(12);
    const std::string& spk = speakerName(st.speaker_en, st.speaker_zh, st.lang_mode);
    font_.draw(10.0f, 3.0f, si12, spk.empty() ? st.current_chapter : spk, COL_AMBER, 0.30f);
    const char* lang = (st.lang_mode == LangMode::EN_ONLY) ? "EN"
                     : (st.lang_mode == LangMode::BILINGUAL ? "EN/ZH" : "ZH");
    font_.drawRight(kBotW - 10.0f, 3.0f, si12, lang, COL_MUTED, 0.30f);

    const bool peek_active = (st.peek_zh_held || st.peek_zh_toggled);
    bool show_en = (st.lang_mode != LangMode::ZH_ONLY) || (st.lang_mode == LangMode::ZH_ONLY && peek_active);
    bool show_zh = (st.lang_mode != LangMode::EN_ONLY) || (st.lang_mode == LangMode::EN_ONLY && peek_active);
    const std::vector<int> en_px = (st.font_size == 1) ? std::vector<int>{14} : std::vector<int>{12};
    const std::vector<int> zh_px = (st.font_size == 1) ? std::vector<int>{14} : std::vector<int>{12};
    TextBlock en, zh;
    if (show_en) en = layoutText(st.text_en, kBotW - 24.0f, 6, en_px);
    if (show_zh) zh = layoutText(st.text_zh, kBotW - 24.0f, 6, zh_px);
    if (!st.reveal_done && !st.fast_skip) {
        revealBlock(en,size_t(std::max(0.f,st.reveal_en_chars)),st.text_en);
        revealBlock(zh,size_t(std::max(0.f,st.reveal_zh_chars)),st.text_zh);
    }
    pageText(en, zh, st.page, show_en && show_zh ? 4 : 8, st.pages, show_en && show_zh);
    C2D_DrawRectSolid(0, 20.0f, 0.25f, kBotW, 186.0f, C2D_Color32(11, 11, 13, 246));
    regions_.push_back({0, 20.0f, kBotW, 186.0f, TA_NEXT});

    float y = 28.0f;
    for (const auto& line : en.lines) {
        font_.draw(12.0f, y, en.size_idx, line, COL_WHITE, 0.30f, true);
        y += en.line_h;
    }
    if (en.height > 0.0f && zh.height > 0.0f) y += 4.0f;
    for (const auto& line : zh.lines) {
        font_.draw(12.0f, y, zh.size_idx, line, COL_ZH, 0.30f, true);
        y += zh.line_h;
    }
    drawPageBadge(st, 310, 190);
    if (st.immersive) return;
    // Bottom 28px quick bar: QSave | QLoad | Lang | Top | Menu
    C2D_DrawRectSolid(0, 206.0f, 0.26f, kBotW, 34.0f, C2D_Color32(11, 11, 13, 245));
    C2D_DrawRectSolid(0, 206.0f, 0.27f, kBotW, 1.0f, COL_LINE);
    static const int labels[5] = {UI_BTN_QSAVE, UI_BTN_QLOAD, UI_BTN_LANG, UI_DOCK_TOP_BTN, UI_BTN_MENU};
    static const uint32_t actions[5] = {TA_QSAVE, TA_QLOAD, TA_LANG, TA_DOCK, TA_MENU};
    for (int i = 0; i < 5; ++i) {
        const bool enabled = actions[i] != TA_QLOAD || st.slot_exists[0];
        drawButton(6.0f + i * 62.0f, 210.0f, 58.0f, 26.0f, ui(labels[i], st.lang_mode), "", false, enabled, actions[i]);
    }
}

void Renderer::drawBacklog(const RenderState& st, const std::vector<BilingualLine>& backlog) {
    drawHeader(st);
    C2D_DrawRectSolid(4, 28, 0.25f, kBotW - 8.0f, 192.0f, COL_PANEL);
    drawFrame(4, 28, kBotW - 8.0f, 192.0f, COL_LINE, 1.0f, 0.27f);
    int si = font_.sizeIndex(12);
    font_.draw(12.0f, 32.0f, si, ui(UI_BACKLOG_TITLE, st.lang_mode), COL_AMBER, 0.30f);
    regions_.push_back({4, 28, kBotW - 20.0f, 96.0f, TA_BACKLOG_UP});
    regions_.push_back({4, 124, kBotW - 20.0f, 96.0f, TA_BACKLOG_DOWN});
    regions_.push_back({kBotW - 60.0f, 30.0f, 56.0f, 22.0f, TA_BACKLOG_CLOSE});

    int total = static_cast<int>(backlog.size());
    int clamped_scroll = (total > 0) ? std::clamp(st.backlog_scroll, 0, total - 1) : 0;
    int start = total - 1 - clamped_scroll;
    float y = 52.0f;
    static const std::vector<int> en_px = {12};
    static const std::vector<int> zh_px = {12};
    const bool show_en = (st.lang_mode != LangMode::ZH_ONLY);
    const bool show_zh = (st.lang_mode != LangMode::EN_ONLY);
    for (int i = start; i >= 0 && y < 212.0f; --i) {
        const BilingualLine& ln = backlog[i];
        const std::string& spk = speakerName(ln.speaker_en, ln.speaker_zh, st.lang_mode);
        float h = spk.empty() ? 0.0f : font_.lineHeight(si);
        TextBlock en, zh;
        if (show_en && !ln.text_en.empty()) {
            en = layoutText(ln.text_en, kBotW - 32.0f, 4, en_px);
            h += en.height;
        }
        if (show_zh && !ln.text_zh.empty()) {
            zh = layoutText(ln.text_zh, kBotW - 32.0f, 4, zh_px);
            h += zh.height;
        }
        if (y + h > 216.0f && y > 52.0f) break;
        if (i == start) {
            C2D_DrawRectSolid(8.0f, y - 1.0f, 0.27f, kBotW - 26.0f, h + 3.0f, C2D_Color32(58, 56, 52, 180));
            drawFrame(8.0f, y - 1.0f, kBotW - 26.0f, h + 3.0f, COL_AMBER, 1.0f, 0.28f);
        }
        if (!spk.empty()) {
            font_.draw(12.0f, y, si, spk, COL_AMBER, 0.30f);
            y += font_.lineHeight(si);
        }
        for (const auto& line : en.lines) {
            if (y + en.line_h > 216.0f) break;
            font_.draw(12.0f, y, en.size_idx, line, COL_WHITE, 0.30f);
            y += en.line_h;
        }
        for (const auto& line : zh.lines) {
            if (y + zh.line_h > 216.0f) break;
            font_.draw(12.0f, y, zh.size_idx, line, COL_ZH, 0.30f);
            y += zh.line_h;
        }
        y += 4.0f;
    }

    // Original scrollbar track + thumb
    drawUiTex(GUI_SCROLL_IDLE, kBotW - 14.0f, 52.0f, 0.28f, 6.0f, 162.0f, 0.8f);
    if (total > 1) {
        float frac = static_cast<float>(clamped_scroll) / static_cast<float>(total - 1);
        float thumb_y = 52.0f + (1.0f - frac) * 134.0f;
        C2D_DrawRectSolid(kBotW - 14.0f, thumb_y, 0.30f, 6.0f, 28.0f, COL_AMBER);
    }
    drawFooter(ui(UI_HINT_BACKLOG, st.lang_mode));
}

void Renderer::drawSettingsList(const RenderState& st) {
    static const int labels[Renderer::kSettingsItemCount] = {
        UI_OPT_LANGUAGE, UI_OPT_DOCK, UI_OPT_BOTTOM_STYLE, UI_OPT_FONT_SIZE,
        UI_OPT_TEXT_SPEED, UI_OPT_DEPTH, UI_OPT_SCREEN, UI_OPT_BGM, UI_OPT_SFX, UI_OPT_AUTO,
        UI_CINEMA, UI_KEYCLICK, UI_VIGNETTE, UI_FOCUS, UI_OPT_REPLAY_OP, UI_OPT_DIAG
    };
    int si = font_.sizeIndex(12);
    constexpr float kBarX = 142.0f, kBarW = 100.0f, kBarH = 6.0f;
    constexpr float kAutoMin = 0.2f, kAutoMax = 5.0f;
    const int scroll = (st.menu_cursor / kSettingsVisibleRows) * kSettingsVisibleRows;
    for (int vis = 0; vis < Renderer::kSettingsVisibleRows && (scroll + vis) < Renderer::kSettingsItemCount; ++vis) {
        const int i = scroll + vis;
        float y = Renderer::kSettingsStartY + static_cast<float>(vis) * Renderer::kSettingsRowH;
        bool sel = (st.menu_cursor == i);
        const bool disabled = !settingEnabled(st.cinema, i);
        if (!disabled && i != kPanelRow) regions_.push_back({8.0f, y, kBotW - 20.0f, Renderer::kSettingsBoxH,
                             TA_ROW0 + static_cast<uint32_t>(i)});
        C2D_DrawRectSolid(6.0f, y, 0.29f, kBotW - 18.0f, Renderer::kSettingsBoxH,
                          sel ? COL_BTN_ON : COL_BTN);
        drawFrame(8.0f, y, kBotW - 20.0f, Renderer::kSettingsBoxH,
                  sel ? COL_AMBER : COL_LINE, 1.0f, 0.31f);
        if (sel) {
            C2D_DrawRectSolid(8.0f, y + 1.0f, 0.32f, 4.0f, Renderer::kSettingsBoxH - 2.0f, COL_AMBER);
        }
        float textY = y + (Renderer::kSettingsBoxH - font_.lineHeight(si)) * 0.5f;
        font_.draw(13.0f, textY, si, ui(labels[i], st.lang_mode), disabled ? COL_MUTED : sel ? COL_AMBER : COL_WHITE, 0.32f);

        char val[64] = "";
        if (i == 0) {
            snprintf(val, sizeof(val), "< %s >", ui(st.lang_mode == LangMode::EN_ONLY ? UI_LANG_EN :
                                                   (st.lang_mode == LangMode::BILINGUAL ? UI_LANG_BI : UI_LANG_ZH),
                                                   st.lang_mode).c_str());
        } else if (i == 1) {
            snprintf(val, sizeof(val), "< %s >", ui(st.subtitle_dock == SubtitleDock::TOP_SCREEN ? UI_DOCK_TOP : UI_DOCK_BOTTOM,
                                                   st.lang_mode).c_str());
        } else if (i == kPanelRow) {
            const int names[]={UI_STYLE_RADIO,UI_STYLE_GRID,UI_STYLE_ARCHIVE};
            const auto color=sel ? COL_AMBER : COL_WHITE;
            // The whole row cycles except for the two explicit controls on top.
            regions_.push_back({8,y,300,kSettingsBoxH,TA_PANEL_NEXT});
            regions_.push_back({100,y,48,kSettingsBoxH,TA_PANEL_PREVIEW});
            regions_.push_back({148,y,34,kSettingsBoxH,TA_PANEL_PREV});
            drawFrame(100,y+1,48,kSettingsBoxH-2,COL_LINE,1,.32f);
            font_.drawCentered(124,textY,si,ui(UI_STYLE_PREVIEW,st.lang_mode),COL_WHITE,.34f);
            font_.drawCentered(165,textY,si,"<",color,.32f);
            font_.drawCentered(233,textY,si,ui(names[st.bottom_style],st.lang_mode),color,.32f);
            font_.drawCentered(293,textY,si,">",color,.32f);
            continue;
        } else if (i == 3) {
            snprintf(val, sizeof(val), "< %s >", ui(st.font_size == 0 ? UI_FONT_STD : UI_FONT_LARGE,
                                                   st.lang_mode).c_str());
        } else if (i == 4) {
            int sp_id = (st.text_speed == 1) ? UI_SPEED_SLOW
                      : (st.text_speed == 2) ? UI_SPEED_FAST
                      : (st.text_speed == 3) ? UI_SPEED_INSTANT : UI_SPEED_STD;
            snprintf(val, sizeof(val), "< %s >", ui(sp_id, st.lang_mode).c_str());
        } else if (i == 5) {
            int d_id = (st.depth_level == 0) ? UI_DEPTH_SOFT : (st.depth_level == 2 ? UI_DEPTH_DEEP : UI_DEPTH_STD);
            snprintf(val, sizeof(val), "< %s >", can_3d_ ? ui(d_id, st.lang_mode).c_str() : "2D");
        } else if (i == 6) {
            const char* mode_lbl = (!can_wide_ || st.screen_mode == 2) ? "400x240 2D"
                : ((st.screen_mode == 0) ? ui(UI_SCREEN_3D, st.lang_mode).c_str() : ui(UI_SCREEN_WIDE, st.lang_mode).c_str());
            snprintf(val, sizeof(val), "< %s >", mode_lbl);
        } else if (i == 10) {
            snprintf(val, sizeof(val), "< %s >", ui(st.cinema ? UI_FILM : UI_CLEAN, st.lang_mode).c_str());
        } else if (i >= 11 && i <= 13) {
            bool on = (i == 11 ? st.keyclick : i == 12 ? st.vignette : st.focus);
            if (disabled) snprintf(val, sizeof(val), "--");
            else snprintf(val, sizeof(val), "< %s >", ui(on ? UI_ON : UI_OFF, st.lang_mode).c_str());
        } else if (i == 14 || i == 15) {
            snprintf(val, sizeof(val), "[A] >");
        } else {
            float frac = 0.0f;
            if (i == 7) {
                frac = std::clamp(st.music_vol, 0.0f, 1.0f);
                snprintf(val, sizeof(val), "%d%%", static_cast<int>(st.music_vol * 100.0f + 0.5f));
            } else if (i == 8) {
                frac = std::clamp(st.sound_vol, 0.0f, 1.0f);
                snprintf(val, sizeof(val), "%d%%", static_cast<int>(st.sound_vol * 100.0f + 0.5f));
            } else {
                frac = std::clamp((st.auto_delay - kAutoMin) / (kAutoMax - kAutoMin), 0.0f, 1.0f);
                snprintf(val, sizeof(val), "%.1f%s", st.auto_delay, ui(UI_SEC_SHORT, st.lang_mode).c_str());
            }
            float barY = y + (Renderer::kSettingsBoxH - kBarH) * 0.5f;
            C2D_DrawRectSolid(kBarX, barY, 0.31f, kBarW, kBarH, C2D_Color32(58, 56, 52, 255));
            C2D_DrawRectSolid(kBarX, barY, 0.32f, kBarW * frac, kBarH, sel ? COL_AMBER : COL_ACCENT);
        }
        font_.drawRight(304.0f, textY, si, val, disabled ? COL_MUTED : sel ? COL_AMBER : COL_WHITE, 0.32f);
    }

    drawPager(st.menu_cursor, kSettingsItemCount, kSettingsVisibleRows);
}

void Renderer::drawDiagnostics(const RenderState& st) {
    drawHeader(st);
    C2D_DrawRectSolid(8.0f, 32.0f, 0.24f, kBotW - 16.0f, 180.0f, COL_PANEL);
    drawNineSlice(GUI_FRAME, 8.0f, 32.0f, kBotW - 16.0f, 180.0f, 14.0f, 14.0f, 12.0f, 12.0f, 0.25f, 0.92f);
    const int si = font_.sizeIndex(12);
    font_.drawCentered(kBotW * 0.5f, 40.0f, si, ui(UI_OPT_DIAG, st.lang_mode), COL_AMBER, 0.30f);

    char buf[96];
    float y = 60.0f;
    auto line = [&](const char* txt, uint32_t col = COL_WHITE) {
        font_.draw(18.0f, y, si, txt, col, 0.30f);
        y += 16.0f;
    };
    snprintf(buf, sizeof(buf), "%s / %s", hw_.modelName(), hw_.compactTier() ? "Compact 64M" : "Full 124M");
    line(buf);
    snprintf(buf, sizeof(buf), "%s  (3D=%s)",
             wide_mode_ ? "800x240 True Wide" : (is_3d_ ? "400x240 Stereo 3D" : "400x240 2D"),
             can_3d_ ? "Yes" : "No");
    line(buf);
    snprintf(buf, sizeof(buf), "Audio: %s  Underruns: %lu",
             st.audio_backend_name.c_str(), static_cast<unsigned long>(st.audio_underruns));
    line(buf, st.audio_is_csnd ? COL_AMBER : COL_WHITE);
    snprintf(buf, sizeof(buf), "Tex %zu/%lu  %.2f/%.0f MiB  %.1f%% hit",
             cache_.size(), static_cast<unsigned long>(max_cache_slots_),
             static_cast<float>(cache_bytes_) / (1024.0f * 1024.0f),
             static_cast<float>(max_cache_bytes_) / (1024.0f * 1024.0f),
             cacheHitRate());
    line(buf);
    snprintf(buf, sizeof(buf), "ms  p50 %.1f  p95 %.1f  p99 %.1f",
             st.frame_p50_ms, st.frame_p95_ms, st.frame_p99_ms);
    line(buf);
    const unsigned total = lines_en_ ? lines_en_->size() : 0;
    snprintf(buf, sizeof(buf), "A8 %d / %lu KiB   ZH %u/%u %.1f%%", font_.pageCount(),
             (unsigned long)(font_.atlasBytes() / 1024), zh_count_, total, total ? 100.0 * zh_count_ / total : 0.0);
    line(buf);
    if (st.audio_is_csnd) {
        font_.drawCentered(kBotW * 0.5f, 184.0f, si, ui(UI_AUDIO_CSND_TIP, st.lang_mode), COL_AMBER, 0.30f);
    }
    drawButton(110.0f, 216.0f, 100.0f, 20.0f, ui(UI_BACK, st.lang_mode), "", false, true, TA_MENU_BACK);
}

void Renderer::drawGalleryBottom(const UiState& ui_state, const RenderState& st, const GalleryData* gallery,
                                 int cursor, int scroll, uint32_t* out_tex, bool* out_locked,
                                 bool in_system_menu) {
    if (!in_system_menu) {
        RenderState hdr = st;
        hdr.current_chapter = ui(UI_GALLERY_TITLE, st.lang_mode);
        drawHeader(hdr);
    }
    int total = gallery ? static_cast<int>(gallery->entries.size()) : 0;
    const int cols = 3, rows = 3;
    const int si = font_.sizeIndex(12);
    const float cell_w = 96.0f;
    const float cell_h = 48.0f;
    const float start_y = in_system_menu ? 44.0f : 32.0f;
    const float row_step = 56.0f;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            int idx = scroll + r * cols + c;
            float x = 12.0f + c * 100.0f;
            float y = start_y + r * row_step;
            regions_.push_back({x, y, cell_w, cell_h, TA_ROW0 + static_cast<uint32_t>(r * cols + c)});
            if (idx >= total) {
                C2D_DrawRectSolid(x, y, 0.28f, cell_w, cell_h, C2D_Color32(11, 11, 13, 140));
                continue;
            }
            bool unlocked = gallery->unlocked[idx] != 0;
            bool sel = (idx == cursor);
            if (unlocked) {
                C2D_SpriteSheet sheet = getOrLoadThumb(gallery->entries[idx].thumb);
                if (sheet) {
                    C2D_Image img = C2D_SpriteSheetGetImage(sheet, 0);
                    C2D_DrawImageAt(img, x, y, 0.28f, nullptr, cell_w / img.subtex->width, cell_h / img.subtex->height);
                } else {
                    C2D_DrawRectSolid(x, y, 0.28f, cell_w, cell_h, COL_PANEL);
                }
            } else {
                C2D_DrawRectSolid(x, y, 0.28f, cell_w, cell_h, sel ? COL_BTN_ON : C2D_Color32(11, 11, 13, 235));
                const char* lock_lbl = (st.lang_mode == LangMode::ZH_ONLY) ? "未解锁" : "LOCKED";
                font_.drawCentered(x + cell_w * 0.5f, y + (cell_h - font_.lineHeight(si)) * 0.5f,
                                   si, lock_lbl, sel ? COL_AMBER : COL_MUTED, 0.30f);
            }
            drawFrame(x, y, cell_w, cell_h, sel ? COL_AMBER : COL_LINE, sel ? 1.5f : 1.0f, 0.31f);
        }
    }
    if (total > 0) {
        int idx = std::clamp(cursor, 0, total - 1);
        if (out_tex) *out_tex = gallery->entries[idx].tex;
        if (out_locked) *out_locked = gallery->unlocked[idx] == 0;
    }
    (void)ui_state;
    if (!in_system_menu) {
        drawFooter(ui(UI_HINT_GALLERY, st.lang_mode));
    }
}

void Renderer::drawPageBadge(const RenderState& st, float x, float y) {
    if (st.pages <= 1 || !st.reveal_done) return;
    auto label = std::to_string(std::min(st.page + 1, st.pages)) + "/" + std::to_string(st.pages);
    font_.drawRight(x, y, font_.sizeIndex(12), label, COL_AMBER, .88f, true);
}

void Renderer::drawPager(int cursor, int count, int perPage) {
    if (count <= perPage) return;
    drawButton(10, 187, 38, 22, "<", "", false, true, TA_PREV_PAGE);
    drawButton(272, 187, 38, 22, ">", "", false, true, TA_NEXT_PAGE);
    auto label = std::to_string(cursor / perPage + 1) + "/" + std::to_string((count + perPage - 1) / perPage);
    font_.drawCentered(160, 192, font_.sizeIndex(12), label, COL_AMBER, .35f);
}

void Renderer::drawSlots(const RenderState& st, const SlotInfo* slots, bool loading) {
    int si = font_.sizeIndex(12);
    int page = (st.menu_cursor / 6)*6;
    for (int i=0; i<6; ++i) {
        int id = page+i+1;
        float x = 12+(i%3)*100, y = 44+(i/3)*72;
        bool selected = st.menu_cursor == page+i;
        regions_.push_back({x,y,96,68,TA_ROW0+uint32_t(i)});
        drawFrame(x,y,96,68,selected ? COL_AMBER : COL_LINE,1,.3f);
        if (!slots) continue;
        const auto& slot = slots[id];
        char label[32];
        snprintf(label,sizeof(label),"%02d",id);
        font_.draw(x+4,y+4,si,label,selected ? COL_AMBER : COL_WHITE,.36f);
        if (!slot.exists) {
            font_.drawCentered(x+48,y+28,si,ui(slot.corrupted ? UI_SLOT_CORRUPTED : UI_SLOT_EMPTY,st.lang_mode),
                               slot.corrupted ? COL_ACCENT : COL_MUTED,.32f);
            continue;
        }
        auto sheet = getOrLoadThumb(slot.tex_id);
        if (!sheet) sheet = getOrLoadTexture(slot.tex_id);
        if (sheet) {
            auto img = C2D_SpriteSheetGetImage(sheet,0);
            C2D_DrawImageAt(img,x+24,y+4,.32f,nullptr,68.f/img.subtex->width,40.f/img.subtex->height);
        }
        snprintf(label,sizeof(label),"%02u",slot.chapter);
        font_.draw(x+4,y+28,si,label,COL_AMBER,.36f);
        time_t stamp = slot.timestamp;
        const auto* tm = std::localtime(&stamp);
        if (tm) {
            std::strftime(label,sizeof(label),"%m/%d %H:%M",tm);
            font_.drawCentered(x+48,y+48,si,label,COL_WHITE,.36f);
        }
    }
    drawPager(st.menu_cursor, 12);
    if (loading && slots && slots[13].exists)
        drawButton(52,187,86,22,ui(UI_AUTO_LOAD,st.lang_mode),"",false,true,TA_LOAD_AUTO);
    font_.drawRight(267,192,si,ui(loading ? UI_LOAD_KEYS : UI_HINT_SAVE_OPS,st.lang_mode),COL_MUTED,.36f);
}

void Renderer::drawSystemMenu(const RenderState& st, const UiState& ui_state, const std::vector<std::string>& chapters,
                              const SlotInfo* slots, const GalleryData* gallery) {
    if (ui_state.show_diagnostics) {
        drawDiagnostics(st);
        return;
    }

    drawHeader(st);
    static const int tabs[5] = {UI_TAB_SAVE, UI_TAB_LOAD, UI_TAB_CHAPTERS, UI_TAB_GALLERY, UI_TAB_SETTINGS};
    for (int i = 0; i < 5; ++i) {
        float x = i * 64.0f;
        bool sel = (static_cast<int>(st.menu_tab) == i);
        regions_.push_back({x, 20.0f, 64.0f, 20.0f, TA_TAB0 + static_cast<uint32_t>(i)});
        C2D_DrawRectSolid(x, 20.0f, 0.28f, 64.0f, 20.0f, sel ? COL_BTN_ON : COL_BTN);
        drawFrame(x, 20.0f, 64.0f, 20.0f, sel ? COL_AMBER : COL_LINE, 1.0f, 0.30f);
        font_.drawCentered(x + 32.0f, 24.0f, font_.sizeIndex(12), ui(tabs[i], st.lang_mode),
                           sel ? COL_AMBER : COL_WHITE, 0.32f);
    }

    int si = font_.sizeIndex(12);
    char line[160];
    if (st.menu_tab == MenuTab::GALLERY) {
        UiState tmp;
        tmp.mode = AppMode::Game;
        uint32_t tex = kNoTex;
        bool locked = false;
        drawGalleryBottom(tmp, st, gallery, st.gallery_index, (st.gallery_index / 9) * 9, &tex, &locked, true);
    } else if (st.menu_tab == MenuTab::SAVE || st.menu_tab == MenuTab::LOAD) {
        drawSlots(st, slots, st.menu_tab == MenuTab::LOAD);
    } else if (st.menu_tab == MenuTab::CHAPTERS) {
        C2D_DrawRectSolid(8.0f, 44.0f, 0.25f, kBotW - 16.0f, 156.0f, COL_PANEL);
        drawFrame(8.0f, 44.0f, kBotW - 16.0f, 156.0f, COL_LINE, 1.0f, 0.27f);
        int total = static_cast<int>(chapters.size());
        int page = (st.menu_cursor / 6) * 6;
        for (int i = 0; i < 6 && (page + i) < total; ++i) {
            int idx = page + i;
            bool sel = (st.menu_cursor == idx);
            float y = 45.0f + i * 23.0f;
            regions_.push_back({12.0f, y, kBotW - 24.0f, 20.0f, TA_ROW0 + static_cast<uint32_t>(i)});
            C2D_DrawRectSolid(10.0f, y, 0.29f, kBotW - 20.0f, 23.0f, sel ? COL_BTN_ON : COL_BTN);
            drawFrame(12.0f, y, kBotW - 24.0f, 20.0f, sel ? COL_AMBER : COL_LINE, 1.0f, 0.30f);
            snprintf(line, sizeof(line), "%02d  %s", idx + 1, chapters[idx].c_str());
            font_.draw(16.0f, y + 4.0f, si, line, sel ? COL_AMBER : COL_WHITE, 0.32f);
        }
        drawPager(st.menu_cursor, total);
    } else {
        drawSettingsList(st);
    }

    drawButton(  8.0f, 212.0f, 96.0f, 24.0f, ui(UI_MENU_RESUME, st.lang_mode), "", false, true, TA_MENU_RESUME);
    drawButton(112.0f, 212.0f, 96.0f, 24.0f, ui(UI_MENU_RETURN_TITLE, st.lang_mode), "", false, true, TA_MENU_TITLE);
    drawButton(216.0f, 212.0f, 96.0f, 24.0f, ui(UI_MENU_EXIT_GAME, st.lang_mode), "", false, true, TA_MENU_EXIT);
    drawFrame(216.0f, 212.0f, 96.0f, 24.0f, COL_ACCENT, 1.0f, 0.33f);

    if (ui_state.confirm_kind != 0 && ui_state.confirm_slot > 0) {
        regions_.clear();
        C2D_DrawRectSolid(0.0f, 0.0f, 0.45f, kBotW, kBotH, C2D_Color32(11, 11, 13, 188));
        C2D_DrawRectSolid(24.0f, 76.0f, 0.46f, kBotW - 48.0f, 88.0f, C2D_Color32(11, 11, 13, 250));
        drawFrame(24.0f, 76.0f, kBotW - 48.0f, 88.0f, ui_state.confirm_kind == 2 ? COL_ACCENT : COL_AMBER, 1.f, 0.47f);
        char msg[128];
        const std::string& fmt = ui(ui_state.confirm_kind == 2 ? UI_CONFIRM_DELETE : UI_CONFIRM_OVERWRITE, st.lang_mode);
        snprintf(msg, sizeof(msg), fmt.c_str(), ui_state.confirm_slot);
        font_.drawCentered(kBotW * 0.5f, 92.0f, si, msg, COL_WHITE, 0.48f);
        drawButton(54.0f, 124.0f, 92.0f, 26.0f, ui(UI_ACCEPT, st.lang_mode), "", true, true, TA_MENU_OK);
        drawButton(174.0f, 124.0f, 92.0f, 26.0f, ui(UI_BACK, st.lang_mode), "", false, true, TA_MENU_BACK);
    }
}

void Renderer::drawTitleBottom(const UiState& ui_state, const RenderState& st, const SlotInfo* slots) {
    const bool en=st.lang_mode==LangMode::EN_ONLY;
    const bool music=ui_state.title_overlay==TitleOverlay::Music && st.cleared;
    if (music || ui_state.title_overlay==TitleOverlay::Journal) {
        const int small=font_.sizeIndex(12), large=font_.sizeIndex(16);
        char info[80];
        font_.draw(18,14,large,music?(en?"MUSIC ROOM":"音乐鉴赏"):(en?"READING ARCHIVE":"阅读档案"),COL_AMBER,.3f);
        C2D_DrawRectSolid(18,40,.3f,284,1,COL_LINE);
        if (music) {
            snprintf(info,sizeof(info),"%02u / %02u",st.track_index+1,st.track_count);
            font_.drawRight(302,16,small,info,COL_MUTED,.3f);
            font_.drawCentered(160,60,large,trackLabel(st.selection),COL_WHITE,.3f);
            for(int i=0;i<5;++i)
                C2D_DrawRectSolid(122+16*i,96,.3f,12,6,meter_>.015f+i*.2f?COL_AMBER:COL_LINE);
            drawButton(18,118,62,30,"<","",false,true,TA_PREV_PAGE);
            bool play=st.listening_paused || st.tape.empty();
            drawButton(86,118,148,30,play?(en?"A Play":"A 播放"):(en?"A Pause":"A 暂停"),"",true,true,TA_MENU_OK);
            drawButton(240,118,62,30,">","",false,true,TA_NEXT_PAGE);
            drawButton(86,155,148,28,st.repeat_track?(en?"Y Repeat":"Y 循环"):(en?"Y Once":"Y 单曲"),"",false,true,TA_REPEAT);
        } else {
            unsigned sec=st.read_ms/1000;
            snprintf(info,sizeof(info),"%02u:%02u:%02u",sec/3600,sec/60%60,sec%60);
            font_.draw(18,54,large,info,COL_WHITE,.3f);
            snprintf(info,sizeof(info),en?"%u lines":"已读 %u 行",st.read_lines);
            font_.drawRight(302,55,small,info,COL_WHITE,.3f);
            font_.draw(18,83,small,std::string(en?"Last   ":"上次   ")+(st.last_read.empty()?"—":st.last_read),COL_MUTED,.3f);
            for(unsigned i=0;i<10;++i) {
                float x=18+58*(i%5), y=112+36*(i/5);
                bool on=st.stamps&(1u<<i);
                drawFrame(x,y,52,30,on?COL_AMBER:COL_LINE,1,.3f);
                snprintf(info,sizeof(info),"%02u",i+1);
                font_.drawCentered(x+26,y+7,small,on?info:"--",on?COL_AMBER:COL_MUTED,.32f);
            }
        }
        drawButton(86,196,148,28,"B  "+ui(UI_BACK,st.lang_mode),"",false,true,TA_MENU_BACK);
        return;
    }
    if (ui_state.title_overlay == TitleOverlay::Diagnostics) {
        drawDiagnostics(st);
        return;
    }
    if (ui_state.title_overlay == TitleOverlay::Settings) {
        RenderState hdr = st;
        hdr.current_chapter = ui(UI_TITLE_SETTINGS, st.lang_mode);
        drawHeader(hdr);
        drawSettingsList(st);
        drawButton(112.0f, 212.0f, 96.0f, 24.0f, ui(UI_BACK, st.lang_mode), "", false, true, TA_MENU_BACK);
        return;
    }
    if (ui_state.title_overlay == TitleOverlay::Load) {
        RenderState hdr = st;
        hdr.current_chapter = ui(UI_TAB_LOAD, st.lang_mode);
        drawHeader(hdr);
        int si = font_.sizeIndex(12);
        drawSlots(st, slots, true);
        drawButton(112.0f, 212.0f, 96.0f, 24.0f, ui(UI_BACK, st.lang_mode), "", false, true, TA_MENU_BACK);
        if (ui_state.confirm_kind != 0 && ui_state.confirm_slot > 0) {
            regions_.clear();
            C2D_DrawRectSolid(0.0f, 0.0f, 0.45f, kBotW, kBotH, C2D_Color32(11, 11, 13, 188));
            C2D_DrawRectSolid(24.0f, 76.0f, 0.46f, kBotW - 48.0f, 88.0f, C2D_Color32(11, 11, 13, 250));
            drawFrame(24.0f, 76.0f, kBotW - 48.0f, 88.0f, COL_ACCENT, 1.f, 0.47f);
            char msg[128];
            const std::string& fmt = ui(UI_CONFIRM_DELETE, st.lang_mode);
            snprintf(msg, sizeof(msg), fmt.c_str(), ui_state.confirm_slot);
            font_.drawCentered(kBotW * 0.5f, 92.0f, si, msg, COL_WHITE, 0.48f);
            drawButton(54.0f, 124.0f, 92.0f, 26.0f, ui(UI_ACCEPT, st.lang_mode), "", true, true, TA_MENU_OK);
            drawButton(174.0f, 124.0f, 92.0f, 26.0f, ui(UI_BACK, st.lang_mode), "", false, true, TA_MENU_BACK);
        }
        return;
    }

    // B-17 fixed: strict zero-overlap grid
    // y: 10..48 luminance-keyed zatotitle, y: 52 subtitle, y: 68 1px divider,
    // y: 74..214 7 proportional 3-slice menu items, y: 222..236 footer
    if (gui_tex_[GUI_ZATOTITLE]) {
        C2D_Image img = C2D_SpriteSheetGetImage(gui_tex_[GUI_ZATOTITLE], 0);
        float s = std::min(190.0f / img.subtex->width, 36.0f / img.subtex->height);
        C2D_DrawImageAt(img, (kBotW - img.subtex->width * s) * 0.5f, 10.0f, 0.25f, nullptr, s, s);
    } else {
        font_.drawCentered(kBotW * 0.5f, 16.0f, font_.sizeIndex(14), "Z.A.T.O.", COL_WHITE, 0.25f);
    }
    font_.drawCentered(kBotW * 0.5f, 50.0f, font_.sizeIndex(12), ui(UI_TITLE_SUBTITLE, st.lang_mode), COL_MUTED, 0.25f);
    C2D_DrawRectSolid(20.0f, 67.0f, 0.25f, kBotW - 40.0f, 1.0f, COL_LINE);

    static const int items[7] = {UI_TITLE_START, UI_TITLE_CONTINUE, UI_TITLE_LOAD, UI_TITLE_GALLERY,
                                 UI_TITLE_SETTINGS, UI_TITLE_CREDITS, UI_TITLE_EXIT};
    for (int i = 0; i < Renderer::kTitleItemCount; ++i) {
        float y = 72.0f + i * 20.0f;
        bool enabled = (i != 1) || ui_state.has_save;
        drawButton(60.0f, y, 200.0f, 18.0f, ui(items[i], st.lang_mode), "",
                   ui_state.title_cursor == i, enabled, TA_TITLE0 + static_cast<uint32_t>(i));
    }
    const int footer=font_.sizeIndex(12);
    font_.drawCentered(62,220,footer,en?"X Archive":"X 档案",COL_AMBER,.32f);
    regions_.push_back({14,216,96,24,TA_JOURNAL});
    if (st.cleared && !ui_state.audio_unavailable) {
        font_.drawCentered(160,220,footer,en?"Y Music":"Y 音乐",COL_AMBER,.32f);
        regions_.push_back({112,216,96,24,TA_MUSIC});
    } else {
        font_.drawCentered(160,220,footer,ui_state.audio_unavailable?
            (en?"No audio":"无声音"):(en?"A OK":"A 确认"),COL_MUTED,.32f);
    }
    font_.drawCentered(258,220,footer,en?"L Lang":"L 语言",COL_MUTED,.32f);
    regions_.push_back({210,216,96,24,TA_LANG});
}

void Renderer::drawFirstLangBottom(const UiState& ui_state, const RenderState& st) {
    drawNineSlice(GUI_FRAME, 18.0f, 26.0f, kBotW - 36.0f, 188.0f, 14.0f, 14.0f, 12.0f, 12.0f, 0.24f, 0.94f);
    const int si14 = font_.sizeIndex(14);
    const int si12 = font_.sizeIndex(12);
    font_.drawCentered(kBotW * 0.5f, 40.0f, si14, "SELECT LANGUAGE / 选择语言", COL_AMBER, 0.30f);
    C2D_DrawRectSolid(38.0f, 62.0f, 0.28f, kBotW - 76.0f, 1.0f, COL_LINE);

    static const char* opts[3] = {"English", "中英双语 (EN + ZH)", "简体中文"};
    for (int i = 0; i < 3; ++i) {
        bool sel = (ui_state.first_lang_cursor == i);
        float y = 76.0f + i * 34.0f;
        drawButton(46.0f, y, kBotW - 92.0f, 26.0f, opts[i], "", sel, true, TA_FIRST_LANG0 + static_cast<uint32_t>(i));
    }
    font_.drawCentered(kBotW * 0.5f, 190.0f, si12, ui(UI_FIRST_LANG_HINT, static_cast<LangMode>(ui_state.first_lang_cursor)), COL_MUTED, 0.30f);
}

void Renderer::drawCreditsBottom(const UiState& ui_state, const RenderState& st) {
    RenderState hdr = st;
    hdr.current_chapter = ui(UI_CREDITS_TITLE, st.lang_mode);
    drawHeader(hdr);
    const int si = font_.sizeIndex(12);
    font_.drawCentered(kBotW * 0.5f, 54.0f, font_.sizeIndex(14), "Z.A.T.O.", COL_AMBER, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 74.0f, si, ui(UI_TITLE_SUBTITLE, st.lang_mode), COL_MUTED, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 98.0f, si,
                       st.lang_mode == LangMode::EN_ONLY ? "Original Game © FERRY // NOPANAMAMAN"
                                                         : "原作版权 © FERRY // NOPANAMAMAN", COL_WHITE, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 118.0f, si,
                       st.lang_mode == LangMode::EN_ONLY ? "Unofficial 3DS Port: starrim"
                                                         : "非官方 3DS 原生移植：starrim", COL_WHITE, 0.30f);
    font_.drawCentered(kBotW * 0.5f, 138.0f, si,
                       st.lang_mode == LangMode::EN_ONLY ? "Fan port only. No copyright infringement intended."
                                                         : "仅供学习交流，无意侵犯版权，版权归原作者所有", COL_MUTED, 0.30f);
    char page[32];
    snprintf(page, sizeof(page), "%d / 4", (ui_state.credits_page % 4) + 1);
    font_.drawCentered(kBotW * 0.5f, 166.0f, si, page, COL_AMBER, 0.30f);
    drawButton(40.0f, 196.0f, 110.0f, 24.0f, ui(UI_PRESS_A, st.lang_mode), "", false, true, TA_CREDITS_NEXT);
    drawButton(170.0f, 196.0f, 110.0f, 24.0f, ui(UI_MENU_TITLE, st.lang_mode), "", false, true, TA_CREDITS_BACK);
}

void Renderer::drawSplashBottom(const RenderState& st) {
    C2D_TargetClear(bottom_, COL_BG);
    C2D_SceneBegin(bottom_);
    drawAmbientBottomBg(0.32f);
    font_.drawCentered(kBotW * 0.5f, 210.0f, font_.sizeIndex(12), ui(UI_SPLASH_BOOT, st.lang_mode), COL_MUTED, 0.30f);
}

void Renderer::drawMovieBottom(const RenderState& st) {
    C2D_TargetClear(bottom_, COL_BG);
    C2D_SceneBegin(bottom_);
    drawAmbientBottomBg(0.28f);

    const int si14 = font_.sizeIndex(14);
    const int si12 = font_.sizeIndex(12);
    const unsigned seconds = st.video_player ? st.video_player->elapsedMs() / 1000 : 0;
    char clock[16];
    snprintf(clock, sizeof(clock), "%02u:%02u", seconds / 60, seconds % 60);
    const auto lang = st.movieLanguage();
    const bool en = lang == LangMode::EN_ONLY;
    font_.draw(24,52,si14,en ? "Z.A.T.O.  /  OP" : "Z.A.T.O.  /  片头",COL_WHITE,.5f,true);
    font_.drawRight(296, 54, si12, clock, COL_AMBER, .5f);

    float prog = (st.video_player) ? st.video_player->progress() : 0.0f;
    if (prog < 0.0f) prog = 0.0f;
    if (prog > 1.0f) prog = 1.0f;
    const float bar_x = 24, bar_y = 84, bar_w = 272, bar_h = 2;
    C2D_DrawRectSolid(bar_x, bar_y, 0.4f, bar_w, bar_h, C2D_Color32(58, 56, 52, 255));
    if (prog > 0.001f) {
        C2D_DrawRectSolid(bar_x, bar_y, 0.45f, roundf(bar_w * prog), bar_h, COL_AMBER);
    }

    const int label = en ? UI_LANG_EN : lang == LangMode::BILINGUAL ? UI_LANG_BI : UI_LANG_ZH;
    drawButton(16,104,288,44,ui(UI_MOVIE_SUB,lang)+"   [X]",
               ui(st.op_sub_mode==4 ? UI_OFF : UI_STATUS_ON,lang),false,true,TA_MOVIE_TOGGLE);
    drawButton(16,160,140,48,ui(UI_BTN_LANG,lang)+"   [L]",
               ui(label,lang),false,true,TA_MOVIE_SUB);
    drawButton(164,160,140,48,ui(UI_MOVIE_SKIP,lang),"[A]",false,true,TA_MOVIE_SKIP);
}

void Renderer::drawBottom(const RenderState& st, const UiState& ui_state,
                          const std::vector<BilingualLine>& backlog,
                          const std::vector<std::string>& chapters,
                          const SlotInfo* slots, const GalleryData* gallery) {
    font_.setWideMode(false);
    if (ui_state.mode == AppMode::Splash) { drawSplashBottom(st); return; }
    if (ui_state.mode == AppMode::Movie) { drawMovieBottom(st); return; }

    C2D_TargetClear(bottom_, COL_BG);
    C2D_SceneBegin(bottom_);
    C2D_DrawRectSolid(0, 0, .04f, kBotW, kBotH, COL_BG);

    if (st.preview_style >= 0) {
        RenderState sample;
        sample.lang_mode = st.lang_mode;
        sample.current_chapter = "Z.A.T.O.";
        sample.tape = "Radio_01";
        const auto& view = ui_state.mode == AppMode::Title ? sample : st;
        if (st.preview_style == 2) drawClassicBottom(view);
        else if (st.preview_style == 1) drawDashboard(view);
        else drawArchiveBottom(view);
        regions_.clear();
        C2D_DrawRectSolid(0,0,.7f,320,32,COL_BG);
        const std::string keys[] = {"<", ui(UI_BACK,st.lang_mode), ui(UI_STYLE_APPLY,st.lang_mode), ">"};
        const uint32_t actions[] = {TA_PREV_PAGE, TA_MENU_BACK, TA_MENU_OK, TA_NEXT_PAGE};
        for (int i=0;i<4;++i) {
            float x = i*80.f;
            regions_.push_back({x,0,80,32,actions[i]});
            drawFrame(x+2,2,76,28,COL_LINE,1,.72f);
            font_.drawCentered(x+40,9,font_.sizeIndex(12),keys[i],COL_AMBER,.75f);
        }
        return;
    }
    switch (ui_state.mode) {
        case AppMode::FirstLangSetup:
            drawFirstLangBottom(ui_state, st);
            break;
        case AppMode::Title:
            drawTitleBottom(ui_state, st, slots);
            break;
        case AppMode::Gallery:
            drawGalleryBottom(ui_state, st, gallery, ui_state.gallery_cursor, ui_state.gallery_scroll, nullptr, nullptr, false);
            break;
        case AppMode::Credits:
            drawCreditsBottom(ui_state, st);
            break;
        case AppMode::Game:
        default:
            if (st.show_menu) drawSystemMenu(st, ui_state, chapters, slots, gallery);
            else if (st.show_backlog) drawBacklog(st, backlog);
            else if (st.lang_mode != LangMode::EN_ONLY && st.poem && st.cinema && lines_zh_ && st.poem_text != kNoTex)
                drawPoem(font_, st.poem, st.poem_seconds, 0, lines_zh_->get(st.poem_text), true);
            else if (st.subtitle_dock == SubtitleDock::BOTTOM_SCREEN) drawReader(st);
            else if (st.immersive) return;
            else if (st.bottom_style == 1) drawDashboard(st);
            else if (st.bottom_style == 2) drawClassicBottom(st);
            else drawArchiveBottom(st);
            if (st.stamp_time>0 && !st.show_menu && !st.show_backlog && !st.immersive &&
                !st.poem && st.subtitle_dock==SubtitleDock::TOP_SCREEN) {
                float y=75.f-12.f*std::max(0.f,(st.stamp_time-.7f)/.15f);
                C2D_DrawRectSolid(82,y,.80f,156,36,COL_BG);
                drawFrame(82,y,156,36,COL_AMBER,2,.81f);
                font_.drawCentered(160,y+10,font_.sizeIndex(14),"// "+st.current_chapter,COL_AMBER,.82f);
            }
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
    if (st.tape.empty() || st.music_vol == 0 || st.tape != last_tape_ || st.reset_meter)
        meter_ = 0;
    else {
        // Compress the dynamic range so quiet ambience still moves the meter.
        const float target=std::clamp(log1pf(st.music_level*90.f)/3.5f,0.f,1.f);
        meter_=std::max(target,meter_-std::max(0.f,st.frame_ms)/250.f);
    }
    last_tape_ = st.tape;
    pumpPreload();
    current_scene_ = &st.cur;
    cinema_ = st.cinema;
    focus_ = st.focus;
    speaker_ = st.speaker_en == "[VADIM]" ? 'g' : st.speaker_en == "[ASYA]" ? 'a' :
               st.speaker_en == "[IRA]" ? 'i' : st.speaker_en == "[MARINA]" ? 'm' :
               st.speaker_en == "[TOSYA]" ? 't' : st.speaker_en == "[LEV]" ? 'l' : 0;
    const auto now = osGetTime();
    const int page = (int(ui_state.mode)<<12) | (int(ui_state.title_overlay)<<8) |
                     (st.show_backlog ? 64 : st.show_menu ? int(st.menu_tab)+1 : 0);
    if (page != previous_page_) {
        if (ui_state.mode == AppMode::Title && (previous_page_ >> 12) != int(AppMode::Title))
            title_since_ = now;
        page_since_ = now;
        previous_page_ = page;
    }
    fade_ = cinema_ ? 1.f - smooth(std::min(1.f, (now-page_since_)/150.f)) : 0.f;
    title_age_ = (now-title_since_)/1000.f;
    if (cursor_goal_ != ui_state.title_cursor) {
        cursor_start_ = cursor_;
        cursor_goal_ = ui_state.title_cursor;
        cursor_since_ = now;
    }
    cursor_ = cursor_start_ + (cursor_goal_-cursor_start_) *
              (cinema_ ? smooth(std::min(1.f,(now-cursor_since_)/80.f)) : 1.f);

    float slider = can_3d_ ? osGet3DSliderState() : 0.0f;
    if (can_3d_ && st.screen_mode != 2) {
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
                setWideMode(false, !want_3d);
            }
        } else {
            mode_debounce_ = 0;
        }
    } else {
        mode_debounce_ = 0;  // Old 2DS (400x240) / New 2DS XL (800x240 wide 2D): no 3D switching.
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
    if (fade_ > 0) C2D_DrawRectSolid(0,0,.99f,320,240,withAlpha(COL_BG,fade_));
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
