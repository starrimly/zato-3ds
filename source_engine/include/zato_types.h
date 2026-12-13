#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace zato {

// Display language mode (default: EN_ONLY)
enum class LangMode : uint8_t {
    EN_ONLY   = 0, // Default: pure English
    BILINGUAL = 1, // Top English, Bottom Chinese (上英下中)
    ZH_ONLY   = 2, // Pure Chinese
};

// Subtitle placement (toggle via Select)
enum class SubtitleDock : uint8_t {
    TOP_SCREEN    = 0, // Traditional ADV textbox overlay on top screen
    BOTTOM_SCREEN = 1, // Unobstructed art on top screen; reader on bottom screen
};

// Binary script (.zbin v2) opcodes -- must match tools/script_compiler.py
enum class OpCode : uint8_t {
    NOP         = 0x00,
    LABEL       = 0x01,
    SAY         = 0x02, // arg0=speaker, arg1=string, flags: 1=extend 2=centered
    SCENE       = 0x03, // arg1=tex/anim (0xFFFFFFFF none), arg2=tag, flags: 1=white 2=anim 4=full 8=sprite
    SHOW        = 0x04, // arg0=pos, arg1=tex/anim/string, arg2=tag, flags: 1=text 2=anim 4=full 8=sprite
    HIDE        = 0x05, // arg2=tag
    PLAY_MUSIC  = 0x06, // arg1=audio id, arg2=fade ms, flags: 1=loop
    STOP_MUSIC  = 0x07, // arg1=fade ms
    PLAY_SOUND  = 0x08, // arg1=audio id
    STOP_SOUND  = 0x09, // arg1=fade ms
    WITH_TRANS  = 0x0A, // arg0=transition type, arg1=duration ms, flags: 1=horizontal punch
    JUMP        = 0x0B, // arg1=target pc
    DATE_SHOW   = 0x0C, // arg1=string index
    DATE_HIDE   = 0x0D,
    SNOW_EFFECT = 0x0E, // arg0=snow id (1..7), arg1=1 show / 0 hide
    PAUSE       = 0x0F, // arg1=ms, flags: 1=hard (not skippable)
    WINDOW      = 0x10, // arg0=1 show / 0 hide
    NVL_CLEAR   = 0x11,
    NVL_SHOW    = 0x12,
    NVL_HIDE    = 0x13,
    MOVIE       = 0x14, // arg1=movie id
    END_GAME    = 0xFF,
};

enum class TransType : uint8_t {
    None          = 0,
    Dissolve      = 1,
    Fade          = 2,
    Punch         = 3,
    SlideInRight  = 4,
    SlideInLeft   = 5,
    SlideOutLeft  = 6,
    SlideOutRight = 7,
    PushLeft      = 8,
    Hold          = 9,
};

enum class LayerKind : uint8_t {
    Full   = 0, // 16:9 full-screen artwork (backgrounds / CGs)
    Sprite = 1, // character sprite, bottom aligned
    Text   = 2, // `show text "..."` overlay
};

struct ScriptInstruction {
    OpCode   op;
    uint8_t  flags;
    uint16_t arg0;
    uint32_t arg1;
    uint32_t arg2;
};

struct Layer {
    uint32_t  tag  = 0;
    uint32_t  tex  = 0xFFFFFFFF; // texture id (Full / Sprite)
    uint32_t  str  = 0xFFFFFFFF; // string index (Text)
    uint32_t  anim = 0xFFFFFFFF; // animation id (0xFFFFFFFF = static)
    uint16_t  anim_frame = 0;
    float     anim_t     = 0.0f;
    bool shaking = false;
    uint8_t actor = 0; // derived from tex_info, never serialized
    LayerKind kind = LayerKind::Full;
    uint8_t   pos  = 0;          // 0=center 1=left 2=right
};

struct Scene {
    std::vector<Layer> layers;
    bool               bg_white = false;
    // Ren'Py may keep several expressions on stage until a later hide.
    // Keep the layers for rollback but only paint the newest expression.
    bool obscured(const Layer& layer) const {
        if (!layer.actor) return false;
        for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
            if (&*it == &layer) break;
            if (it->actor == layer.actor && it->pos == layer.pos) return true;
        }
        return false;
    }
    void clear() { layers.clear(); bg_white = false; }
};

struct BilingualLine {
    uint32_t    id_hash = 0;
    std::string speaker_en;
    std::string speaker_zh;
    std::string text_en;
    std::string text_zh;
};

// SAY instruction flag bits (shared with tools/script_compiler.py).
constexpr uint8_t kSayFlagExtend   = 0x01;
constexpr uint8_t kSayFlagCentered = 0x02;
constexpr uint8_t kSayFlagNoWait   = 0x04;
constexpr uint8_t kSayFlagNewline  = 0x08;
constexpr uint8_t kSayFlagNvl      = 0x10;

struct NvlLine {
    std::string speaker_en;
    std::string speaker_zh;
    std::string text_en;
    std::string text_zh;
};

struct SaveSlotData {
    uint32_t magic;       // 'ZATO'
    uint32_t version;     // 2
    uint32_t pc;          // instruction index of the pending SAY
    uint32_t layer_count;
    uint32_t bgm_id;
    uint8_t  lang_mode;
    uint8_t  subtitle_dock;
    uint8_t  snow_mask;
    uint8_t  nvl_visible;
    uint8_t  window_visible;
    uint8_t  date_visible;
    uint16_t date_str;
    uint64_t timestamp;
    char     preview[96]; // first line of the current text (UTF-8, truncated)
    // followed by layer_count * {u32 tag, u32 tex, u8 kind, u8 pos, u16 pad}
};

constexpr uint32_t kNoTex = 0xFFFFFFFF;

} // namespace zato
