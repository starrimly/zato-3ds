#pragma once
#include "zato_types.h"
#include "font.h"
#include "string_table.h"
#include <citro2d.h>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace zato {

class VideoPlayer;  // forward decl: RenderState carries the OP video player.

enum class MenuTab : uint8_t {
    SAVE     = 0,
    LOAD     = 1,
    CHAPTERS = 2,
    GALLERY  = 3,
    SETTINGS = 4,
};

enum class AppMode : uint8_t {
    Splash  = 0,
    Title   = 1,
    Game    = 2,
    Gallery = 3,
    Credits = 4,
    Movie   = 5,
};

// Bottom-screen touch actions (immediate-mode regions registered while drawing)
enum TouchAction : uint32_t {
    TA_NONE = 0,
    TA_LANG = 1, TA_DOCK = 2, TA_PEEK = 3, TA_QSAVE = 4, TA_QLOAD = 5,
    TA_AUTO = 6, TA_LOG = 7, TA_HIDE = 8, TA_MENU = 9,
    TA_NEXT = 10,
    TA_TAB0 = 20, TA_TAB1 = 21, TA_TAB2 = 22, TA_TAB3 = 23, TA_TAB4 = 24,
    TA_MENU_UP = 30, TA_MENU_DOWN = 31, TA_MENU_OK = 32, TA_MENU_BACK = 33,
    TA_MENU_RESUME = 34, TA_MENU_TITLE = 35, TA_MENU_EXIT = 36,
    TA_TITLE0 = 40, TA_TITLE1 = 41, TA_TITLE2 = 42, TA_TITLE3 = 43, TA_TITLE4 = 44, TA_TITLE5 = 45,
    TA_TITLE6 = 46,
    TA_BACKLOG_UP = 50, TA_BACKLOG_DOWN = 51, TA_BACKLOG_CLOSE = 52,
    TA_GALLERY_PREV = 60, TA_GALLERY_NEXT = 61, TA_GALLERY_OPEN = 62, TA_GALLERY_BACK = 63,
    TA_CREDITS_NEXT = 70, TA_CREDITS_BACK = 71,
    TA_MOVIE_SKIP = 80,
    TA_ROW0 = 100, // menu rows: TA_ROW0 + index
};

struct SlotInfo {
    bool        exists = false;
    std::string preview;
    uint64_t    timestamp = 0;
};

// Persistent Steam-original GUI texture slots (romfs:/tex/gui_*.t3x).
// Loaded once in init(); every draw site falls back to the previous
// solid-rectangle look when a sheet failed to load.
enum GuiTex : int {
    GUI_TEXTBOX = 0,
    GUI_NAMEBOX = 1,
    GUI_MAIN_MENU = 2,
    GUI_GAME_MENU = 3,
    GUI_NVL = 4,
    GUI_FRAME = 5,
    GUI_BTN_IDLE = 6,
    GUI_BTN_HOVER = 7,
    GUI_COUNT = 8,
};

struct GalleryEntry {
    uint32_t tex   = kNoTex;
    uint32_t thumb = kNoTex;
};

struct GalleryData {
    std::vector<GalleryEntry> entries;
    std::vector<uint8_t>      unlocked;    // parallel to entries
    std::vector<std::string>  thumb_paths; // from thumb_manifest.zstr
};

struct UiState {
    AppMode mode = AppMode::Splash;
    int     title_cursor = 0;
    int     splash_stage = 0;
    float   splash_t = 0.0f;
    bool    has_save = false;
    int     gallery_cursor = 0;
    int     gallery_scroll = 0;
    uint32_t gallery_tex = kNoTex;
    bool    gallery_locked = false;
    int     credits_page = 0;
    bool    settings_open = false;
};

struct RenderState {
    // ---- scene ----
    Scene     cur;
    Scene     prev;
    TransType trans = TransType::None;
    float     trans_t = 0.0f;
    float     trans_dur = 0.0f;
    bool      trans_h = false;

    // ---- dialogue ----
    std::string speaker_en, speaker_zh, text_en, text_zh;
    bool        text_centered = false;
    bool        waiting = false;

    // Typewriter reveal (S2-T02b): say_seq bumps on each new line; reveal_chars
    // counts revealed UTF-8 characters (45 chars/sec); reveal_done gates input.
    uint32_t    say_seq = 0;
    float       reveal_chars = 0.0f;
    bool        reveal_done = true;
    // Independent EN / ZH typewriter cursors (W5): each string reveals at its
    // own character count so a long translation can never truncate the other.
    float       reveal_en_chars = 0.0f;
    float       reveal_zh_chars = 0.0f;
    bool        fast_skip = false;

    bool                 nvl_visible = false;
    float                nvl_alpha = 0.0f;
    std::vector<NvlLine> nvl_lines;

    bool  window_visible = true;
    float window_alpha = 1.0f;

    bool     date_visible = false;
    uint32_t date_str = 0;

    uint8_t snow_mask = 0;

    std::string current_chapter;
    std::string current_bgm_name;

    LangMode     lang_mode = LangMode::EN_ONLY;
    SubtitleDock subtitle_dock = SubtitleDock::TOP_SCREEN;
    bool         peek_zh_held = false;
    bool         peek_zh_toggled = false;   // T05: tap-to-toggle peek translation
    VideoPlayer* video_player = nullptr;   // T05: OP intro video player (may be null)
    bool         hide_ui = false;
    bool         auto_play = false;
    bool         show_backlog = false;
    bool         show_menu = false;

    MenuTab  menu_tab = MenuTab::SAVE;
    int      menu_cursor = 0;
    int      backlog_scroll = 0;
    int      gallery_index = 0;
    uint32_t gallery_tex_id = kNoTex;
    int      gallery_total = 0;
    bool     slot_exists[13] = {false};

    float music_vol = 0.85f;
    float sound_vol = 1.00f;
    float auto_delay = 2.2f;

    // 0 = Auto (3D slider -> stereoscopic 3D / Wide 2D), 1 = Lock Wide 2D.
    uint8_t screen_mode = 0;
    // Parallax multiplier applied to the physical 3D slider (default 1.0).
    float   stereo_depth = 1.0f;

    std::string toast_msg;
    float       toast_timer = 0.0f;

    float fps = 60.0f;
    float frame_ms = 0.0f;
};

struct TouchRegion {
    float    x, y, w, h;
    uint32_t action;
};

// UTF-8-safe truncation: returns the first `max_chars` code points of `s`
// without ever splitting a multibyte character (S2-T02b typewriter support).
std::string utf8Prefix(const std::string& s, size_t max_chars);

// UTF-8 code point count (lead bytes only).
size_t utf8CharCount(const std::string& s);

struct TextBlock {
    std::vector<std::string> lines;
    int   size_idx = 0;
    float line_h = 0.0f;
    float height = 0.0f;
};

struct Particle {
    float   x, y, vx, vy, size, alpha;
    uint8_t depth;
};

struct SnowGroup {
    std::vector<Particle> parts;
    int         count = 0;
    float       vxmin = 0, vxmax = 0, vymin = 0, vymax = 0;
    const char* tex = "";
    float       smin = 4, smax = 8;
    bool        streak = false;
    bool        active = false;
};

class Renderer {
public:
    // Settings list layout constants (bottom screen, 6 rows, clear of the
    // 34..56 top bar; T05 fixed values).
    static constexpr int   kTitleItemCount = 7; // 0 NEW,1 CONT,2 LOAD,3 GALLERY,4 SETTINGS,5 CREDITS,6 EXIT
    // 7 rows: language, dock, BGM, SFX, auto delay, screen mode, return.
    static constexpr int   kSettingsItemCount = 7;
    static constexpr float kSettingsStartY = 56.0f;
    static constexpr float kSettingsRowH = 23.0f;
    static constexpr float kSettingsBoxH = 20.0f;

    // Two full black frame round-trips: flushes both buffers of every target
    // so boot / mode switches never show stale double-buffer residue (T06a).
    void clearBootBuffers();
    // Switch wide (800x240) vs stereoscopic 3D, rebuild targets, clear black.
    void setWideMode(bool wide);

    bool init(const UiText* ui);
    void shutdown();

    void renderFrame(const RenderState& st, const UiState& ui,
                     const std::vector<BilingualLine>& backlog,
                     const std::vector<std::string>& chapters,
                     const SlotInfo* slots,
                     const GalleryData* gallery);

    uint32_t hitTest(uint16_t x, uint16_t y) const;
    void     clearTouchRegions() { regions_.clear(); }

    void updateParticles(float dt, uint8_t snow_mask);

    // ---- textures ----
    C2D_SpriteSheet getOrLoadTexture(uint32_t tex_id);
    void            preloadTextureAsync(uint32_t tex_id);
    void            pumpPreload();
    void            clearUnusedTextures(const std::vector<uint32_t>& keep);
    void            setNamedTexture(const std::string& name, uint32_t id);
    uint32_t        namedTexture(const std::string& name) const;
    void            setManifests(std::vector<std::string> tex, std::vector<std::string> thumb);
    void            setLineTables(const StringTable* en, const StringTable* zh);

    FontAtlas& font() { return font_; }
    bool is3D() const { return is_3d_; }

    // Framebuffer capture for the remote debug harness (RGBA8, top-down).
    void capture(gfxScreen_t screen, gfx3dSide_t side, std::vector<uint8_t>& rgba, int& w, int& h);

private:
    // ---- drawing ----
    void drawTop(C3D_RenderTarget* target, const RenderState& st, const UiState& ui,
                 const GalleryData* gallery, float eye);
    void drawBottom(const RenderState& st, const UiState& ui,
                    const std::vector<BilingualLine>& backlog,
                    const std::vector<std::string>& chapters,
                    const SlotInfo* slots, const GalleryData* gallery);
    void drawGameTop(const RenderState& st, float eye);
    void updateSpriteFade(const Scene& sc, float dt);
    void drawScene(const Scene& sc, float alpha, float x_off, float y_off, float eye);
    void drawSnow(float eye);
    void drawTextBox(const RenderState& st, float eye);
    void drawNvl(const RenderState& st, float eye);
    void drawDate(const RenderState& st, float eye);
    void drawToast(const RenderState& st, float eye);
    void drawTitleTop(const UiState& ui, float eye);
    void drawSplashTop(const UiState& ui, float eye);

    void drawDashboard(const RenderState& st);
    void drawReader(const RenderState& st);
    void drawBacklog(const RenderState& st, const std::vector<BilingualLine>& backlog);
    void drawSystemMenu(const RenderState& st, const std::vector<std::string>& chapters,
                        const SlotInfo* slots, const GalleryData* gallery);
    void drawTitleBottom(const UiState& ui, const RenderState& st);
    void drawGalleryBottom(const UiState& ui, const GalleryData* gallery, int cursor, int scroll,
                           uint32_t* out_tex, bool* out_locked);
    void drawCreditsBottom(const UiState& ui, const RenderState& st);
    void drawSplashBottom();
    void drawMovieBottom(const RenderState& st);
    void drawSettingsList(const RenderState& st);

    // ---- helpers ----
    TextBlock layoutText(const std::string& text, float max_w, int max_lines, const std::vector<int>& px);
    void drawFrame(float x, float y, float w, float h, uint32_t color, float thickness, float depth);
    void drawButton(float x, float y, float w, float h, const std::string& label, const std::string& sub,
                    bool active, bool enabled, uint32_t action);
    void drawHeader(const RenderState& st);
    void drawFooter(const std::string& hint);
    const std::string& ui(int idx, LangMode m) const;
    C2D_SpriteSheet getOrLoadThumb(uint32_t thumb_id);
    void recreateTargets();

    // ---- persistent GUI textures ----
    bool loadUiTextures();
    void freeUiTextures();
    bool drawUiTex(int which, float x, float y, float depth, float w, float h, float alpha);
    bool drawBtnTex(float x, float y, float w, float h, bool hover, float depth, float alpha);
    void drawTitleSnow(float eye);

    // ---- worker ----
    void workerLoop();

    const UiText* ui_ = nullptr;
    const StringTable* lines_en_ = nullptr;
    const StringTable* lines_zh_ = nullptr;
    FontAtlas     font_;

    C3D_RenderTarget* top_left_  = nullptr;
    C3D_RenderTarget* top_right_ = nullptr;
    C3D_RenderTarget* bottom_    = nullptr;
    bool  is_3d_ = false;
    bool  wide_mode_ = false;
    bool  can_wide_ = true;   // Old 2DS 单屏硬件无 800x240 视差宽屏
    int   mode_debounce_ = 0;

    std::vector<std::string> tex_manifest_;
    std::vector<std::string> thumb_manifest_;
    std::unordered_map<std::string, uint32_t> named_;

    // Persistent UI sheets (romfs:/tex/gui_*.t3x), null-safe per slot.
    C2D_SpriteSheet gui_tex_[GUI_COUNT] = {};

    struct CacheEntry {
        C2D_SpriteSheet sheet = nullptr;
        uint32_t        last_use = 0;
    };
    std::unordered_map<uint32_t, CacheEntry> cache_;
    std::unordered_map<uint32_t, CacheEntry> thumb_cache_;
    uint32_t use_counter_ = 0;

    std::vector<TouchRegion> regions_;
    SnowGroup groups_[7];

    // Sprite fade-in (S2-T02b): per-position slot tracking so a new character
    // sprite eases in over ~0.18s instead of popping in at full alpha.
    uint16_t prev_sprite_tex_[4] = {0, 0, 0, 0};
    float    sprite_alpha_[4]    = {1.0f, 1.0f, 1.0f, 1.0f};
    uint64_t last_fade_tick_     = 0;

    // async preload
    std::thread             worker_;
    std::mutex              mtx_;
    std::condition_variable cv_;
    std::deque<uint32_t>    req_queue_;
    std::deque<uint32_t>    pending_;
    struct DoneItem { uint32_t id; uint8_t* data; size_t size; };
    std::deque<DoneItem>    done_queue_;
    bool                    worker_stop_ = false;
};

} // namespace zato
