#pragma once
#include "zato_types.h"
#include "font.h"
#include "op_subtitles.h"
#include "hardware_profile.h"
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
    Splash         = 0,
    Title          = 1,
    Game           = 2,
    Gallery        = 3,
    Credits        = 4,
    Movie          = 5,
    FirstLangSetup = 6,
};

// Bottom-screen touch actions (immediate-mode regions registered while drawing)
enum TouchAction : uint32_t {
    TA_NONE = 0,
    TA_LANG = 1, TA_DOCK = 2, TA_PEEK = 3, TA_QSAVE = 4, TA_QLOAD = 5,
    TA_AUTO = 6, TA_LOG = 7, TA_HIDE = 8, TA_MENU = 9,
    TA_NEXT = 10,
    TA_FONT = 12, TA_DEPTH = 13, TA_DIAG = 14,
    TA_TAB0 = 20, TA_TAB1 = 21, TA_TAB2 = 22, TA_TAB3 = 23, TA_TAB4 = 24,
    TA_MENU_UP = 30, TA_MENU_DOWN = 31, TA_MENU_OK = 32, TA_MENU_BACK = 33,
    TA_MENU_RESUME = 34, TA_MENU_TITLE = 35, TA_MENU_EXIT = 36,
    TA_TITLE0 = 40, TA_TITLE1 = 41, TA_TITLE2 = 42, TA_TITLE3 = 43, TA_TITLE4 = 44, TA_TITLE5 = 45,
    TA_TITLE6 = 46,
    TA_BACKLOG_UP = 50, TA_BACKLOG_DOWN = 51, TA_BACKLOG_CLOSE = 52,
    TA_GALLERY_PREV = 60, TA_GALLERY_NEXT = 61, TA_GALLERY_OPEN = 62, TA_GALLERY_BACK = 63,
    TA_CREDITS_NEXT = 70, TA_CREDITS_BACK = 71,
    TA_MOVIE_SKIP = 80, TA_LOAD_AUTO = 81, TA_MOVIE_SUB = 82, TA_PREV_PAGE = 83, TA_NEXT_PAGE = 84,
    TA_FIRST_LANG0 = 85, TA_FIRST_LANG1 = 86, TA_FIRST_LANG2 = 87,
    TA_JOURNAL = 88, TA_MUSIC, TA_REPEAT, TA_MOVIE_TOGGLE,
    TA_PANEL_PREV, TA_PANEL_NEXT, TA_PANEL_PREVIEW,
    TA_ROW0 = 100, // menu rows: TA_ROW0 + index
};

struct SlotInfo {
    bool        exists = false;
    bool        corrupted = false;
    std::string preview;
    uint64_t    timestamp = 0;
    uint32_t    tex_id = kNoTex;
    unsigned    chapter = 0;
};

// Persistent Steam-original GUI texture slots (romfs:/tex/gui_*.t3x).
enum GuiTex : int {
    GUI_TEXTBOX = 0,
    GUI_TEXTBOXCG = 1,
    GUI_NAMEBOX = 2,
    GUI_MAIN_MENU = 3,
    GUI_GAME_MENU = 4,
    GUI_NVL = 5,
    GUI_FRAME = 6,
    GUI_NOTIFY = 7,
    GUI_SKIP = 8,
    GUI_BTN_IDLE = 9,
    GUI_BTN_HOVER = 10,
    GUI_SLOT_IDLE = 11,
    GUI_SLOT_HOVER = 12,
    GUI_CHECK = 13,
    GUI_RADIO = 14,
    GUI_SLIDER_IDLE = 15,
    GUI_SLIDER_HOVER = 16,
    GUI_SCROLL_IDLE = 17,
    GUI_SCROLL_HOVER = 18,
    GUI_ZATOTITLE = 19,
    GUI_EP1 = 20,
    GUI_EP2 = 21,
    GUI_EP3 = 22,
    GUI_COUNT = 23,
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

enum class TitleOverlay : uint8_t {
    None        = 0,
    Settings    = 1,
    Load        = 2,
    Diagnostics = 3, Journal, Music,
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
    float zoom = 1, pan_x = 0, pan_y = 0;
    bool    gallery_locked = false;
    int     credits_page = 0;
    TitleOverlay title_overlay = TitleOverlay::None;
    bool    show_diagnostics = false;
    int     first_lang_cursor = 1; // default highlight: Bilingual
    bool    audio_unavailable = false;
    uint8_t confirm_kind = 0; // 0=None, 1=Overwrite, 2=Delete
    int     confirm_slot = -1;
};

struct RenderState {
    bool cleared = false;
    bool immersive = false, listening_paused = false, repeat_track = true;
    unsigned track_index = 0, track_count = 0;
    unsigned read_lines = 0, read_ms = 0, stamps = 0;
    std::string last_read, selection;
    float stamp_time = 0;
    int poem = 0;
    uint32_t poem_text = kNoTex;
    float poem_seconds = 0;
    bool jammed = false;
    bool reset_meter = false;
    float music_level = 0;
    int preview_style = -1;
    float progress = 0;
    std::string tape;
    // ---- scene ----
    Scene     cur;
    Scene     prev;
    TransType trans = TransType::None;
    float     trans_t = 0.0f;
    float     trans_dur = 0.0f;
    bool      trans_h = false;

    // ---- dialogue ----
    std::string speaker_en, speaker_zh, text_en, text_zh;
    uint32_t    side_tex = kNoTex;
    bool        text_centered = false;
    bool        waiting = false;

    // Typewriter reveal (S2-T02b): say_seq bumps on each new line; reveal_chars
    // counts revealed UTF-8 characters (45 chars/sec); reveal_done gates input.
    // Opening only: follow, EN, bilingual, ZH, off.
    int op_sub_mode = 0;
    int op_sub_previous = 0;
    LangMode movieLanguage() const {
        int mode = op_sub_mode == 4 ? op_sub_previous : op_sub_mode;
        return mode ? static_cast<LangMode>(mode-1) : lang_mode;
    }
    void changeMovieLanguage(bool toggle) {
        if (toggle) {
            if (op_sub_mode == 4) op_sub_mode = op_sub_previous;
            else { op_sub_previous = op_sub_mode; op_sub_mode = 4; }
        } else {
            int next = (int(movieLanguage())+1)%3;
            // Only the initial preference follows the story. L never unmutes.
            if (op_sub_mode == 4) op_sub_previous = next + 1;
            else op_sub_mode = next + 1;
        }
    }
    unsigned moviePreference() const {
        return op_sub_mode == 4 ? 4+op_sub_previous : op_sub_mode;
    }
    void restoreMoviePreference(unsigned bits) {
        op_sub_previous = bits & 3;
        op_sub_mode = bits & 4 ? 4 : op_sub_previous;
    }
    // Shared by title and in-game Settings. Only committed choices need saving.
    bool handlePanelInput(uint32_t keys, uint32_t touch) {
        if (preview_style >= 0) {
            if ((keys & KEY_B) || touch == TA_MENU_BACK) {
                preview_style = -1;
                return false;
            }
            if (!(keys & KEY_A) && touch != TA_MENU_OK) {
                if ((keys & KEY_DLEFT) || touch == TA_PREV_PAGE) preview_style = (preview_style + 2) % 3;
                else if ((keys & KEY_DRIGHT) || touch == TA_NEXT_PAGE) preview_style = (preview_style + 1) % 3;
                return false;
            }
            bottom_style = uint8_t(preview_style);
            preview_style = -1;
        } else {
            if ((keys & KEY_X) || touch == TA_PANEL_PREVIEW) {
                preview_style = bottom_style;
                return false;
            }
            if ((keys & KEY_DLEFT) || touch == TA_PANEL_PREV) bottom_style = (bottom_style + 2) % 3;
            else if ((keys & (KEY_DRIGHT | KEY_A)) || touch == TA_PANEL_NEXT) bottom_style = (bottom_style + 1) % 3;
            else return false;
        }
        immersive = false;
        subtitle_dock = SubtitleDock::TOP_SCREEN;
        return true;
    }
    size_t page = 0;
    mutable size_t pages = 1; // measured by the active screen layout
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
    bool     slot_exists[14] = {false};

    float music_vol = 0.85f;
    float sound_vol = 1.00f;
    float auto_delay = 2.2f;

    // 0 = Auto (3D slider -> stereoscopic 3D / mono 2D), 1 = Lock Wide 2D, 2 = 400x240 mono.
    uint8_t screen_mode = 2;
    // Parallax multiplier applied to the physical 3D slider (default 1.0).
    float   stereo_depth = 1.0f;
    // v2.0 UI & quality preferences (persisted in settings.bin v3).
    uint8_t bottom_style = 0; // 0 = Radio, 1 = Quick Grid, 2 = Soviet Archive
    uint8_t font_size    = 0; // 0 = 12px, 1 = 14px
    bool cinema = true, keyclick = false, vignette = true, focus = true;
    uint8_t text_speed   = 0; // 0 = Standard (45cps), 1 = Slow (25cps), 2 = Fast (90cps), 3 = Instant (0)
    uint8_t depth_level  = 1; // 0 = Soft (0.6x), 1 = Standard (1.0x), 2 = Deep (1.35x)

    std::string toast_msg;
    float       toast_timer = 0.0f;
    bool        hard_pause_skip_hint = false;

    float fps = 60.0f;
    float frame_ms = 0.0f;
    float frame_p50_ms = 16.6f;
    float frame_p95_ms = 16.6f;
    float frame_p99_ms = 16.6f;
    std::string audio_backend_name = "None";
    bool        audio_is_csnd = false;
    uint32_t    audio_underruns = 0;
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

inline void pageText(TextBlock& en, TextBlock& zh, size_t page, size_t capacity, size_t& pages, bool share = false) {
    if (share && en.lines.size()+zh.lines.size() <= capacity*2 && en.line_h == zh.line_h)
        capacity *= 2;
    pages = 1;
    for (auto* b : {&en, &zh}) {
        pages = std::max(pages, (b->lines.size()+capacity-1) / capacity);
    }
    const size_t start = std::min(page, pages - 1) * capacity;
    for (auto* b : {&en, &zh}) {
        size_t first = std::min(start, b->lines.size());
        size_t last = std::min(first + capacity, b->lines.size());
        b->lines.erase(b->lines.begin()+last, b->lines.end());
        b->lines.erase(b->lines.begin(), b->lines.begin()+first);
        b->height = b->lines.size() * b->line_h;
    }
}

inline std::string speakerName(const std::string& en, const std::string& zh, LangMode lang) {
    if (lang == LangMode::ZH_ONLY || en.empty()) return zh;
    if (lang == LangMode::EN_ONLY || zh.empty() || en == zh) return en;
    auto bare = [](const std::string& s) { return s.front() == '[' && s.back() == ']' ? s.substr(1,s.size()-2) : s; };
    return bare(zh) + " / " + bare(en);
}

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
    // Settings list layout constants.
    static constexpr int   kPanelRow = 2;
    static constexpr int   kTitleItemCount = 7; // 0 NEW,1 CONT,2 LOAD,3 GALLERY,4 SETTINGS,5 CREDITS,6 EXIT
    // Presentation switches precede the final replay and diagnostics actions.
    static bool settingEnabled(bool cinema, int row) {
        return cinema || row < 11 || row > 13;
    }
    static constexpr int   kSettingsItemCount = 16;
    static constexpr int   kSettingsVisibleRows = 8;
    static constexpr float kSettingsStartY = 44.0f;
    static constexpr float kSettingsRowH = 18.0f;
    static constexpr float kSettingsBoxH = 18.0f;

    // Two full black frame round-trips: flushes both buffers of every target
    // so boot / mode switches never show stale double-buffer residue (T06a).
    void clearBootBuffers();
    // Switch wide (800x240) vs stereoscopic 3D, rebuild targets, clear black.
    void setWideMode(bool wide, bool mono = false);
    // Apply persisted user config (screen_mode, stereo_depth) immediately on boot/change (B-13).
    void applyConfig(const RenderState& st);

    bool init(const UiText* ui, const HardwareProfile& hw = HardwareProfile{});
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
    bool isWideMode() const { return wide_mode_; }
    size_t cacheBytes() const { return cache_bytes_; }
    size_t cacheSlots() const { return cache_.size(); }
    float  cacheHitRate() const {
        uint64_t total = cache_hits_ + cache_misses_;
        return total > 0 ? (100.0f * static_cast<float>(cache_hits_) / static_cast<float>(total)) : 100.0f;
    }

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
    unsigned zh_count_ = 0;
    void drawScene(const Scene& sc, float alpha, float x_off, float y_off, float eye,
                   float frame_h = 0.0f, LangMode lang_mode = LangMode::EN_ONLY,
                   float base_depth = 0.10f);
    void drawSnow(float eye, bool behind = false);
    int previous_page_ = -1;
    uint64_t page_since_ = 0, title_since_ = 0, cursor_since_ = 0;
    float fade_ = 0, cursor_ = 0, cursor_start_ = 0, title_age_ = 0;
    int cursor_goal_ = -1;
    const Scene* current_scene_ = nullptr;
    char speaker_ = 0;
    bool cinema_ = true, focus_ = true;
    void drawTextBox(const RenderState& st, float eye);
    void drawNvl(const RenderState& st, float eye);
    void drawDate(const RenderState& st, float eye);
    void drawToast(const RenderState& st, float eye);
    void drawTitleTop(const UiState& ui, const RenderState& st, float eye);
    void drawSplashTop(const UiState& ui, float eye);
    void drawFirstLangTop(const UiState& ui, float eye);

    void drawPager(int cursor, int count, int perPage = 6);
    void drawPageBadge(const RenderState& st, float x, float y);
    void drawSlots(const RenderState&, const SlotInfo*, bool loading);
    float meter_ = 0;
    std::string last_tape_;
    void drawClassicBottom(const RenderState& st);
    void drawArchiveBottom(const RenderState& st);
    void drawDashboard(const RenderState& st);
    void drawReader(const RenderState& st);
    void drawBacklog(const RenderState& st, const std::vector<BilingualLine>& backlog);
    void drawSystemMenu(const RenderState& st, const UiState& ui, const std::vector<std::string>& chapters,
                        const SlotInfo* slots, const GalleryData* gallery);
    void drawDiagnostics(const RenderState& st);
    void drawTitleBottom(const UiState& ui, const RenderState& st, const SlotInfo* slots);
    void drawFirstLangBottom(const UiState& ui, const RenderState& st);
    void drawGalleryBottom(const UiState& ui, const RenderState& st, const GalleryData* gallery,
                           int cursor, int scroll, uint32_t* out_tex, bool* out_locked,
                           bool in_system_menu = false);
    void drawCreditsBottom(const UiState& ui, const RenderState& st);
    void drawSplashBottom(const RenderState& st);
    void drawMovieBottom(const RenderState& st);
    void drawSettingsList(const RenderState& st);

    // ---- helpers ----
    TextBlock layoutText(const std::string& text, float max_w, int max_lines, const std::vector<int>& px);
    struct DialogueLayoutCache {
        bool valid = false;
        size_t page = 0, pages = 1;
        uint32_t say_seq = 0;
        uint32_t en_chars = 0;
        uint32_t zh_chars = 0;
        LangMode lang_mode = LangMode::EN_ONLY;
        bool peek_active = false;
        uint8_t font_size = 0;
        bool has_portrait = false;
        bool wide_mode = false;
        float text_w = 0.0f;
        TextBlock en;
        TextBlock zh;
        float total_h = 0.0f;
        float box_h = 76.0f;
    };
    const DialogueLayoutCache& getDialogueLayout(const RenderState& st);
    void drawFrame(float x, float y, float w, float h, uint32_t color, float thickness, float depth);
    void drawNineSlice(int which, float x, float y, float w, float h,
                       float bl, float br, float bt, float bb, float depth, float alpha = 1.0f);
    void drawThreeSliceH(int which, float x, float y, float w, float h,
                         float bl, float br, float depth, float alpha = 1.0f);
    void drawButton(float x, float y, float w, float h, const std::string& label, const std::string& sub,
                    bool active, bool enabled, uint32_t action);
    void drawAmbientBottomBg(float alpha = 1.0f);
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
    OpSubtitles subtitles_;

    C3D_RenderTarget* top_left_  = nullptr;
    C3D_RenderTarget* top_right_ = nullptr;
    C3D_RenderTarget* bottom_    = nullptr;
    HardwareProfile hw_{};
    bool  is_3d_ = false;
    bool  wide_mode_ = false;
    bool  can_wide_ = true;   // Old 2DS 单屏硬件无 800x240 视差宽屏
    bool  can_3d_ = true;     // Old 2DS & New 2DS XL 无裸眼 3D
    int   mode_debounce_ = 0;

    std::vector<std::string> tex_manifest_;
    std::vector<std::string> thumb_manifest_;
    std::unordered_map<std::string, uint32_t> named_;

    // Persistent UI sheets (romfs:/tex/gui_*.t3x), null-safe per slot.
    C2D_SpriteSheet gui_tex_[GUI_COUNT] = {};

    struct CacheEntry {
        C2D_SpriteSheet sheet = nullptr;
        uint32_t        last_use = 0;
        size_t          bytes = 0;
    };
    std::unordered_map<uint32_t, CacheEntry> cache_;
    std::unordered_map<uint32_t, CacheEntry> thumb_cache_;
    uint32_t use_counter_ = 0;
    size_t   cache_bytes_ = 0;
    uint32_t max_cache_slots_ = 40;
    size_t   max_cache_bytes_ = 20u * 1024u * 1024u;
    uint64_t cache_hits_ = 0;
    uint64_t cache_misses_ = 0;

    std::vector<TouchRegion> regions_;
    SnowGroup groups_[7];


    DialogueLayoutCache dlg_cache_;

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
