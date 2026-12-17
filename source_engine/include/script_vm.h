#pragma once
#include "audio_engine.h"
#include "renderer.h"
#include "string_table.h"
#include "zato_types.h"
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace zato {

struct AnimDef {
    uint32_t first = 0;
    uint16_t count = 0;
    bool     loop = true;
};

struct AnimFrame {
    uint32_t tex = kNoTex;
    uint16_t dur_ms = 100;
};

// Inline typewriter event parsed out of SAY text: {w=sec}, {cps=N}, {/cps}.
enum class TextEventKind : uint8_t {
    Wait = 0,
    Cps = 1,
    ResetCps = 2,
};

struct TextEvent {
    uint32_t      char_offset = 0; // UTF-8 code points of clean text before event
    TextEventKind kind = TextEventKind::Wait;
    float         value = 0.0f;
};

// Strip {w=..}/{cps=..}/{/cps} (and any other {tag}) from `raw`, producing pure
// UTF-8 `clean_out` plus code-point-offset events in `events_out`.
void parseTimedText(const std::string& raw, std::string& clean_out,
                    std::vector<TextEvent>& events_out);

struct RollbackSnapshot {
    uint32_t pc = 0;           // PC of the SAY instruction
    uint32_t say_base_pc = 0;
    Scene    cur;
    uint32_t bgm_id = kNoTex;
    std::string current_bgm_name;
    std::string current_chapter;
    uint32_t side_tex = kNoTex;
    uint8_t  snow_mask = 0;
    bool     nvl_visible = false;
    std::vector<NvlLine> nvl_lines;
    bool     window_visible = true;
    bool     date_visible = false;
    uint32_t date_str = 0;
    std::string speaker_en, speaker_zh, text_en, text_zh;
    bool     text_centered = false;
    size_t   backlog_count = 0;
};

class ScriptVM {
public:
    bool init(const char* romfs_prefix, AudioEngine* audio, Renderer* renderer);
    void shutdown();

    void restart();
    void advance(bool force_skip = false);
    void update(float dt);
    void finishReveal();
    void jumpToChapter(uint32_t chapter_idx);
    bool skipTransition();
    bool isTransitioning() const { return state_.trans != TransType::None; }
    bool previousPage();
    bool isNoWait() const { return say_no_wait_; }
    bool isWaiting() const { return waiting_for_input_; }
    bool hasEnded() const { return ended_; }
    bool hasDialogueBox() const;
    bool canRollback() const {
        return rollback_stack_.size() >= 2 ||
               (!rollback_stack_.empty() && (!waiting_for_input_ || pause_timer_ > 0.0f || state_.trans != TransType::None));
    }
    size_t rollbackDepth() const { return rollback_stack_.size(); }
    bool rollback();
    bool jumpToBacklogOffset(int scroll_from_latest);
    uint32_t pendingMovieId() const { return pending_movie_id_; }
    void clearPendingMovie() { pending_movie_id_ = kNoTex; }

    // settings.bin (magic 'ZSET', CRC32-protected, atomic rename).
    bool loadSettings();
    bool saveSettings() const;
    std::vector<uint32_t> musicLibrary() const;
    void recordReading(float dt);
    bool saveJournal() const;
    bool loadJournal();
    bool hasSettingsFile() const;
    void setSaveRoot(const std::string& root) { save_root_ = root; }
    const std::string& saveRoot() const { return save_root_; }

    static constexpr int kAuto = 13; // 0 = quick, 1..12 = original manual slots
    bool saveSlot(int slot);
    bool loadSlot(int slot);
    bool deleteSlot(int slot);
    void refreshSlotStatus();
    SlotInfo slotInfo(int slot) const;
    bool     hasAnySave() const;

    int      galleryCount() const { return static_cast<int>(gallery_.entries.size()); }
    uint32_t galleryTexAt(int idx) const;
    void     markSeen(uint32_t tex_id);
    void     loadProgress();
    void     saveProgress();

    uint32_t findAudioBySubstring(const char* sub) const;

    void showToast(const std::string& msg, float sec = 1.8f);

    RenderState& state() { return state_; }
    const std::vector<BilingualLine>& backlog() const { return backlog_; }
    const std::vector<std::string>& chapterNames() const { return chapter_names_; }
    const std::vector<uint32_t>& chapterPcs() const { return chapter_pcs_; }
    uint32_t instructionCount() const { return static_cast<uint32_t>(code_.size()); }
    uint32_t pc() const { return pc_; }
    const StringTable& linesEn() const { return en_lines_; }
    const StringTable& linesZh() const { return zh_lines_; }
    const GalleryData& gallery() const { return gallery_; }

private:
    void executeUntilWait();
    void pushBacklog(uint32_t line_idx, uint32_t speaker_idx);
    void handleSay(const ScriptInstruction& ins, uint32_t pc_index, bool silent);
    uint32_t findSayBase(uint32_t say_pc) const;
    void rebuildExtendChain(uint32_t base_pc, uint32_t say_pc);
    void resetRevealState();
    float baseCps() const;
    void applyRollbackSnapshot(const RollbackSnapshot& snap);
    void snapshotScene();
    uint8_t actorFor(uint32_t id) const { return id < tex_info_.size() ? tex_info_[id] >> 16 : 0; }
    void layerShow(uint32_t tag, uint32_t tex, LayerKind kind, uint8_t pos, uint32_t anim, uint32_t str);
    Layer* findLayer(uint32_t tag);
    void layerHide(uint32_t tag);
    void scheduleLookahead();
    void updateAnimations(Scene& sc, float dt);
    void startTransition(TransType t, float dur, bool horizontal);

    std::vector<ScriptInstruction> code_;
    std::vector<uint32_t>          chapter_pcs_;
    std::vector<std::string>       chapter_names_;
    std::vector<AnimDef>           anims_;
    std::vector<AnimFrame>         anim_frames_;
    std::vector<uint32_t>          tex_info_;   // per texture: kind | gallery<<8
    std::vector<std::string>       tex_manifest_;
    std::vector<std::string>       snd_manifest_;
    std::vector<std::string>       thumb_manifest_;
    std::unordered_map<std::string, uint32_t> named_tex_;

    StringTable en_lines_;
    StringTable zh_lines_;
    StringTable speakers_en_;
    StringTable speakers_zh_;

    std::vector<BilingualLine> backlog_;
    std::deque<RollbackSnapshot> rollback_stack_;
    std::vector<NvlLine>       nvl_lines_;
    RenderState  state_;
    GalleryData  gallery_;
    std::vector<uint8_t> seen_;
    uint32_t max_pc_ = 0;

    bool chapter_save_pending_ = false;
    std::vector<uint8_t> read_bits_;
    float sub_ms_ = 0;
    unsigned idle_ms_ = 0, last_read_pc_ = 0;
    AudioEngine* audio_    = nullptr;
    Renderer*    renderer_ = nullptr;
    std::string  save_root_ = "sdmc:/3ds/zato-3ds";

    uint32_t pc_ = 0;
    float    pause_timer_ = 0.0f;
    float    pause_initial_dur_ = 0.0f;
    float    auto_timer_  = 0.0f;
    bool     pause_hard_  = false;
    bool     hard_pause_skip_armed_ = false;
    bool     trans_blocking_ = false;
    bool     waiting_for_input_ = false;
    bool     snapshot_taken_ = false;
    bool     ended_ = false;

    // ---- incremental SAY / timed text (S5-W5) ----
    uint32_t say_base_pc_ = 0;      // first non-extend SAY of the visible chain
    uint32_t pending_movie_id_ = kNoTex;
    bool     say_no_wait_ = false;  // current line had {nw} / F_SAY_NO_WAIT

    std::vector<TextEvent> events_en_, events_zh_;
    size_t   ev_en_idx_ = 0;
    size_t   ev_zh_idx_ = 0;
    float    cps_en_ = 45.0f;
    float    cps_zh_ = 45.0f;
    float    wait_en_ = 0.0f;
    float    wait_zh_ = 0.0f;
};

} // namespace zato
