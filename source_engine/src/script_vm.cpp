#include "script_vm.h"
#include "util.h"
#include <3ds.h>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/stat.h>

namespace zato {

namespace {
const std::string kEmpty;
constexpr uint32_t kSaveMagic = 0x4F54415A; // 'ZATO'
constexpr uint32_t kProgMagic = 0x4752505A; // 'ZPRG'
constexpr uint32_t kSaveVersionV2 = 2;
constexpr uint32_t kSaveVersionV3 = 3;
constexpr uint32_t kSettingsMagic = 0x5445535A; // 'ZSET'
constexpr uint32_t kSettingsVersionV1 = 1;
constexpr uint32_t kSettingsVersion = 2;
constexpr uint32_t kLayerRecordBytes = 20;      // u32*4 + u8*4
constexpr uint32_t kMaxSaveLayers = 64;
constexpr size_t   kMaxRollback = 128;

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

bool readWholeFile(const std::string& path, std::vector<uint8_t>& out) {
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long sz = ftell(f);
    if (sz < 0 || sz > 4 * 1024 * 1024) { fclose(f); return false; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    out.resize(static_cast<size_t>(sz));
    bool ok = out.empty() || fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

struct SettingsFileV1 {
    uint32_t magic;      // 'ZSET' = 0x5445535A
    uint32_t version;    // 1
    uint8_t  lang_mode;
    uint8_t  subtitle_dock;
    uint8_t  screen_mode;
    uint8_t  pad;
    float    music_vol;
    float    sound_vol;
    float    auto_delay;
    float    stereo_depth;
    uint32_t crc32;      // CRC32 over all preceding bytes
};

struct SettingsFile {
    uint32_t magic;      // 'ZSET' = 0x5445535A
    uint32_t version;    // 2
    uint8_t  lang_mode;
    uint8_t  subtitle_dock;
    uint8_t  screen_mode;
    uint8_t  bottom_style; // 0 = radio, 1 = quick grid, 2 = Soviet archive
    uint8_t  font_size;    // 0 = 14px, 1 = 16px
    uint8_t  depth_level;  // 0 = 0.6x, 1 = 1.0x, 2 = 1.35x
    uint8_t  text_speed;   // 0 = Standard (45cps), 1 = Slow (25cps), 2 = Fast (90cps), 3 = Instant (0)
    uint8_t  pad;
    float    music_vol;
    float    sound_vol;
    float    auto_delay;
    float    stereo_depth;
    uint32_t crc32;      // CRC32 over all preceding bytes
};

bool endsWithSpace(const std::string& s) {
    if (s.empty()) return true;
    const char c = s.back();
    return c == ' ' || c == '\n' || c == '\r' || c == '\t';
}

bool startsWithPunct(const std::string& s) {
    if (s.empty()) return true;
    static const char* kPunct = ".,!?;:'\"-";
    return std::strchr(kPunct, s.front()) != nullptr;
}

// Advance one language track independently: reveal chars at cps, honour {w}
// pauses, and support cps=0 (instant until the next inline event).
void stepTrack(const std::vector<TextEvent>& events, size_t& ev_idx, float& cps,
               float& wait_sec, float& reveal, size_t total, float dt, float base_cps) {
    if (wait_sec > 0.0f) {
        wait_sec -= dt;
        if (wait_sec > 0.0f) return;
        wait_sec = 0.0f;
    }
    if (reveal >= static_cast<float>(total) && ev_idx >= events.size()) {
        reveal = static_cast<float>(total);
        return;
    }
    for (int guard = 0; guard < 64; ++guard) {
        if (cps <= 0.0f) {
            float target = (ev_idx < events.size()) ? static_cast<float>(events[ev_idx].char_offset)
                                                    : static_cast<float>(total);
            if (target > reveal) reveal = target;
        } else {
            reveal += cps * dt;
            if (reveal > static_cast<float>(total)) reveal = static_cast<float>(total);
        }
        bool consumed = false;
        while (ev_idx < events.size() && static_cast<float>(events[ev_idx].char_offset) <= reveal) {
            const TextEvent& e = events[ev_idx++];
            consumed = true;
            if (e.kind == TextEventKind::Wait) {
                if (static_cast<float>(e.char_offset) < reveal)
                    reveal = static_cast<float>(e.char_offset);
                if (e.value > wait_sec) wait_sec = e.value;
                return;
            } else if (e.kind == TextEventKind::Cps) {
                cps = e.value;
            } else {
                cps = base_cps;
            }
        }
        if (cps > 0.0f) break;
        if (!consumed && ev_idx >= events.size()) {
            reveal = static_cast<float>(total);
            break;
        }
        if (reveal >= static_cast<float>(total) && ev_idx >= events.size()) break;
    }
    if (reveal > static_cast<float>(total)) reveal = static_cast<float>(total);
}

bool fileExists(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

// v3 files end with a CRC32 over everything before it.
bool verifySaveCrc(const std::vector<uint8_t>& buf) {
    if (buf.size() < 4 + sizeof(SaveSlotData)) return false;
    uint32_t stored = 0;
    memcpy(&stored, buf.data() + buf.size() - 4, 4);
    return crc32Update(0, buf.data(), buf.size() - 4) == stored;
}

enum class SaveValidation : uint8_t {
    Missing = 0,
    Valid = 1,
    Corrupted = 2,
};

SaveValidation validateSaveBuffer(const std::vector<uint8_t>& buf, SaveSlotData& hdr_out, size_t& layer_count_out) {
    if (buf.size() < sizeof(SaveSlotData)) return SaveValidation::Corrupted;
    memcpy(&hdr_out, buf.data(), sizeof(hdr_out));
    if (hdr_out.magic != kSaveMagic) return SaveValidation::Corrupted;

    if (hdr_out.version == kSaveVersionV3) {
        if (hdr_out.layer_count > kMaxSaveLayers) return SaveValidation::Corrupted;
        const size_t need = sizeof(SaveSlotData) + static_cast<size_t>(hdr_out.layer_count) * kLayerRecordBytes + sizeof(uint32_t);
        if (buf.size() != need || !verifySaveCrc(buf)) return SaveValidation::Corrupted;
        layer_count_out = hdr_out.layer_count;
        return SaveValidation::Valid;
    }
    if (hdr_out.version == kSaveVersionV2) {
        if (hdr_out.layer_count > 65536) return SaveValidation::Corrupted;
        const size_t avail = (buf.size() - sizeof(SaveSlotData)) / kLayerRecordBytes;
        layer_count_out = std::min<size_t>(hdr_out.layer_count, avail);
        return SaveValidation::Valid;
    }
    return SaveValidation::Corrupted;
}

void ensureSaveDirs(const std::string& save_root) {
    if (save_root == "sdmc:/3ds/zato-3ds") {
        mkdir("sdmc:/3ds", 0777);
    }
    mkdir(save_root.c_str(), 0777);
    mkdir((save_root + "/saves").c_str(), 0777);
}

// Write bytes, verify the temp file, keep a .bak rollback copy, rename, verify
// the final file, then drop the backup. Any failure restores the old save.
bool commitSaveFile(const std::string& path, const std::vector<uint8_t>& data) {
    std::string tmp = path + ".tmp";
    std::string bak = path + ".bak";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    if (ok && fflush(f) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    std::vector<uint8_t> probe;
    if (!ok || !readWholeFile(tmp, probe) || probe != data) {
        remove(tmp.c_str());
        return false;
    }
    bool had_old = fileExists(path.c_str());
    if (had_old) {
        remove(bak.c_str());
        if (rename(path.c_str(), bak.c_str()) != 0) had_old = false;
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        remove(tmp.c_str());
        if (had_old) rename(bak.c_str(), path.c_str());
        return false;
    }
    if (!readWholeFile(path, probe) || probe != data) {
        remove(path.c_str());
        if (had_old) rename(bak.c_str(), path.c_str());
        return false;
    }
    if (had_old) remove(bak.c_str());
    return true;
}


bool loadManifest(std::vector<std::string>& out, const char* path) {
    out.clear();
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    uint32_t count = 0;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "ZSTR", 4) != 0 || fread(&count, 4, 1, f) != 1) {
        fclose(f);
        return false;
    }
    if (count > 65536) { fclose(f); return false; }
    out.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t len = 0;
        if (fread(&len, 4, 1, f) != 1) break;
        std::string s(len, '\0');
        if (len > 0 && fread(&s[0], 1, len, f) != len) break;
        out.push_back(std::move(s));
    }
    fclose(f);
    return true;
}

std::string slotPath(const std::string& save_root, int slot) {
    if (slot == ScriptVM::kAuto) return save_root + "/save_auto.dat";
    char path[256];
    snprintf(path, sizeof(path), "%s/saves/slot%02d.sav", save_root.c_str(), slot);
    return path;
}
} // namespace

static std::string visibleCaption(const std::string& text) {
    std::string result;
    bool tag = false;
    for (char c : text) {
        if (c == '{') tag = true;
        if (!tag) result += c;
        if (c == '}') tag = false;
    }
    return result;
}

void parseTimedText(const std::string& raw, std::string& clean_out,
                    std::vector<TextEvent>& events_out) {
    clean_out.clear();
    events_out.clear();
    uint32_t chars = 0;
    size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] == '{') {
            size_t close = raw.find('}', i + 1);
            if (close == std::string::npos) { ++i; continue; } // drop stray tag opener
            std::string tag = raw.substr(i + 1, close - i - 1);
            if (tag.compare(0, 2, "w=") == 0) {
                TextEvent e;
                e.char_offset = chars;
                e.kind = TextEventKind::Wait;
                e.value = std::strtof(tag.c_str() + 2, nullptr);
                if (e.value < 0.0f) e.value = 0.0f;
                if (e.value > 30.0f) e.value = 30.0f;
                events_out.push_back(e);
            } else if (tag.compare(0, 4, "cps=") == 0) {
                TextEvent e;
                e.char_offset = chars;
                e.kind = TextEventKind::Cps;
                e.value = static_cast<float>(std::atoi(tag.c_str() + 4));
                if (e.value < 0.0f) e.value = 0.0f;
                if (e.value > 1000.0f) e.value = 1000.0f;
                events_out.push_back(e);
            } else if (tag == "/cps") {
                TextEvent e;
                e.char_offset = chars;
                e.kind = TextEventKind::ResetCps;
                e.value = 45.0f;
                events_out.push_back(e);
            }
            else if (tag != "nw") clean_out.append(raw, i, close - i + 1);
            i = close + 1;
            continue;
        }
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        clean_out.push_back(static_cast<char>(c));
        if ((c & 0xC0) != 0x80) ++chars;
        ++i;
    }
}

bool ScriptVM::hasSettingsFile() const {
    return fileExists((save_root_ + "/settings.bin").c_str());
}

bool ScriptVM::loadSettings() {
    std::string path = save_root_ + "/settings.bin";
    std::vector<uint8_t> buf;
    if (!readWholeFile(path, buf)) return false;

    auto clampf = [](float v, float lo, float hi, float fallback) {
        if (v != v) return fallback; // reject NaN from a dirty card
        return std::clamp(v, lo, hi);
    };
    auto applyDepthFromLevel = [&](uint8_t lvl) {
        if (lvl == 0) state_.stereo_depth = 0.6f;
        else if (lvl == 2) state_.stereo_depth = 1.35f;
        else state_.stereo_depth = 1.0f;
    };

    if (buf.size() == sizeof(SettingsFile)) {
        SettingsFile sf{};
        memcpy(&sf, buf.data(), sizeof(sf));
        if (sf.magic != kSettingsMagic || sf.version != kSettingsVersion) return false;
        uint32_t stored = 0;
        memcpy(&stored, buf.data() + sizeof(SettingsFile) - sizeof(uint32_t), sizeof(stored));
        if (crc32Update(0, buf.data(), sizeof(SettingsFile) - sizeof(uint32_t)) != stored) return false;

        state_.lang_mode = static_cast<LangMode>(std::min<uint32_t>(sf.lang_mode, 2));
        state_.subtitle_dock = static_cast<SubtitleDock>(std::min<uint32_t>(sf.subtitle_dock, 1));
        state_.screen_mode = static_cast<uint8_t>(std::min<uint32_t>(sf.screen_mode, 2));
        state_.bottom_style = static_cast<uint8_t>(std::min<uint32_t>(sf.bottom_style, 2));
        state_.font_size = static_cast<uint8_t>(std::min<uint32_t>(sf.font_size, 1));
        state_.depth_level = static_cast<uint8_t>(std::min<uint32_t>(sf.depth_level, 2));
        state_.text_speed = static_cast<uint8_t>(std::min<uint32_t>(sf.text_speed, 3));
        state_.cinema = !(sf.pad & 1);
        state_.keyclick = sf.pad & 2;
        state_.vignette = !(sf.pad & 4);
        state_.focus = !(sf.pad & 8);
        state_.cleared = sf.pad & 16;
        state_.restoreMoviePreference(sf.pad >> 5);
        state_.music_vol = clampf(sf.music_vol, 0.0f, 1.0f, 0.85f);
        state_.sound_vol = clampf(sf.sound_vol, 0.0f, 1.0f, 1.00f);
        state_.auto_delay = clampf(sf.auto_delay, 0.2f, 5.0f, 2.2f);
        state_.stereo_depth = clampf(sf.stereo_depth, 0.25f, 1.8f, 1.0f);
        applyDepthFromLevel(state_.depth_level);
    } else if (buf.size() == sizeof(SettingsFileV1)) {
        SettingsFileV1 sf{};
        memcpy(&sf, buf.data(), sizeof(sf));
        if (sf.magic != kSettingsMagic || sf.version != kSettingsVersionV1) return false;
        uint32_t stored = 0;
        memcpy(&stored, buf.data() + sizeof(SettingsFileV1) - sizeof(uint32_t), sizeof(stored));
        if (crc32Update(0, buf.data(), sizeof(SettingsFileV1) - sizeof(uint32_t)) != stored) return false;

        state_.lang_mode = static_cast<LangMode>(std::min<uint32_t>(sf.lang_mode, 2));
        state_.subtitle_dock = static_cast<SubtitleDock>(std::min<uint32_t>(sf.subtitle_dock, 1));
        state_.screen_mode = static_cast<uint8_t>(std::min<uint32_t>(sf.screen_mode, 2));
        state_.music_vol = clampf(sf.music_vol, 0.0f, 1.0f, 0.85f);
        state_.sound_vol = clampf(sf.sound_vol, 0.0f, 1.0f, 1.00f);
        state_.auto_delay = clampf(sf.auto_delay, 0.2f, 5.0f, 2.2f);
        state_.stereo_depth = clampf(sf.stereo_depth, 0.25f, 1.8f, 1.0f);
    } else {
        return false;
    }

    if (audio_) {
        audio_->setMusicVolume(state_.music_vol);
        audio_->setSoundVolume(state_.sound_vol);
    }
    if (renderer_) {
        renderer_->applyConfig(state_);
    }
    return true;
}

std::vector<uint32_t> ScriptVM::musicLibrary() const {
    std::vector<uint32_t> ids;
    if (!state_.cleared) return ids;
    for (const auto& ins : code_)
        if (ins.op == OpCode::PLAY_MUSIC && (ins.flags & 1) && ins.arg1 < snd_manifest_.size() &&
            std::find(ids.begin(), ids.end(), ins.arg1) == ids.end()) ids.push_back(ins.arg1);
    return ids;
}

// Optional sidecar. A bit per SAY instruction counts rereads only once.
struct JournalHeader {
    uint32_t magic, instructions, elapsed, stamps, chapter;
};

bool ScriptVM::saveJournal() const {
    auto it = std::find(chapter_names_.begin(), chapter_names_.end(), state_.last_read);
    JournalHeader h{0x314a415a, instructionCount(), state_.read_ms, state_.stamps,
                    uint32_t(it - chapter_names_.begin())};
    std::vector<uint8_t> data(sizeof(h)+read_bits_.size()+4);
    memcpy(data.data(), &h, sizeof(h));
    memcpy(data.data()+sizeof(h), read_bits_.data(), read_bits_.size());
    uint32_t crc = crc32Update(0,data.data(),data.size()-4);
    memcpy(data.data()+data.size()-4,&crc,4);
    return commitSaveFile(save_root_+"/reading.bin", data);
}

bool ScriptVM::loadJournal() {
    std::vector<uint8_t> data;
    JournalHeader h;
    uint32_t crc;
    if (!readWholeFile(save_root_+"/reading.bin",data) || data.size()!=sizeof(h)+read_bits_.size()+4) return false;
    memcpy(&h,data.data(),sizeof(h));
    memcpy(&crc,data.data()+data.size()-4,4);
    if (h.magic!=0x314a415a || h.instructions!=instructionCount() ||
        crc!=crc32Update(0,data.data(),data.size()-4)) return false;
    memcpy(read_bits_.data(),data.data()+sizeof(h),read_bits_.size());
    state_.read_ms=h.elapsed;
    state_.stamps=h.stamps;
    state_.last_read=h.chapter<chapter_names_.size()?chapter_names_[h.chapter]:"";
    state_.read_lines=0;
    for (auto b:read_bits_) state_.read_lines+=__builtin_popcount(b);
    return true;
}

void ScriptVM::recordReading(float dt) {
    auto& s=state_;
    if (s.show_menu || s.show_backlog || s.preview_style>=0 || !waiting_for_input_ ||
        ended_ || !pc_ || pc_>code_.size() || code_[pc_-1].op!=OpCode::SAY) return;
    auto chapter=std::find(chapter_names_.begin(),chapter_names_.end(),s.current_chapter);
    unsigned idx=unsigned(chapter-chapter_names_.begin());
    if (chapter!=chapter_names_.end() && idx<32 && !(s.stamps & (1u<<idx))) {
        s.stamps |= 1u<<idx;
        if (!s.fast_skip && !s.immersive) s.stamp_time=.85f;
    }
    if (s.fast_skip || s.hide_ui || dt<=0 || dt>.1f) return;
    if (last_read_pc_!=pc_) { idle_ms_=0; last_read_pc_=pc_; }
    if (idle_ms_>=60000) return;
    sub_ms_+=dt*1000;
    unsigned ms=unsigned(sub_ms_);
    sub_ms_-=ms;
    idle_ms_+=ms;
    s.read_ms+=std::min<unsigned>(ms,UINT32_MAX-s.read_ms);
    s.last_read=s.current_chapter;
    auto& bits=read_bits_[(pc_-1)/8];
    unsigned mask=1u<<((pc_-1)%8);
    if (!(bits&mask)) { bits|=mask; ++s.read_lines; }
}

bool ScriptVM::saveSettings() const {
    ensureSaveDirs(save_root_);
    SettingsFile sf{};
    sf.magic = kSettingsMagic;
    sf.version = kSettingsVersion;
    sf.lang_mode = static_cast<uint8_t>(std::min<uint32_t>(static_cast<uint32_t>(state_.lang_mode), 2));
    sf.subtitle_dock = static_cast<uint8_t>(std::min<uint32_t>(static_cast<uint32_t>(state_.subtitle_dock), 1));
    sf.screen_mode = std::min<uint8_t>(state_.screen_mode, 2);
    sf.bottom_style = std::min<uint8_t>(state_.bottom_style, 2);
    sf.font_size = std::min<uint8_t>(state_.font_size, 1);
    sf.depth_level = std::min<uint8_t>(state_.depth_level, 2);
    sf.pad = (!state_.cinema) | (state_.keyclick << 1) | (!state_.vignette << 2) | (!state_.focus << 3) | (state_.cleared << 4) | (state_.moviePreference() << 5);
    sf.text_speed = std::min<uint8_t>(state_.text_speed, 3);
    sf.music_vol = std::clamp(state_.music_vol, 0.0f, 1.0f);
    sf.sound_vol = std::clamp(state_.sound_vol, 0.0f, 1.0f);
    sf.auto_delay = std::clamp(state_.auto_delay, 0.2f, 5.0f);
    sf.stereo_depth = std::clamp(state_.stereo_depth, 0.25f, 1.8f);
    sf.crc32 = crc32Update(0, reinterpret_cast<const uint8_t*>(&sf), offsetof(SettingsFile, crc32));
    std::vector<uint8_t> data(sizeof(sf));
    memcpy(data.data(), &sf, sizeof(sf));
    return commitSaveFile(save_root_ + "/settings.bin", data);
}

bool ScriptVM::init(const char* romfs_prefix, AudioEngine* audio, Renderer* renderer) {
    audio_ = audio;
    renderer_ = renderer;
    std::string p(romfs_prefix);

    en_lines_.loadFromFile((p + "/strings_en.zstr").c_str());
    zh_lines_.loadFromFile((p + "/strings_zh.zstr").c_str());
    speakers_en_.loadFromFile((p + "/speakers_en.zstr").c_str());
    speakers_zh_.loadFromFile((p + "/speakers_zh.zstr").c_str());
    if (!en_lines_.size() || en_lines_.size() != zh_lines_.size() ||
        !speakers_en_.size() || speakers_en_.size() != speakers_zh_.size()) return false;
    loadManifest(tex_manifest_, (p + "/tex_manifest.zstr").c_str());
    loadManifest(snd_manifest_, (p + "/snd_manifest.zstr").c_str());
    loadManifest(thumb_manifest_, (p + "/thumb_manifest.zstr").c_str());

    {
        FILE* f = fopen((p + "/tex_info.bin").c_str(), "rb");
        if (f) {
            char magic[4];
            uint32_t count = 0;
            if (fread(magic, 1, 4, f) == 4 && memcmp(magic, "ZTEX", 4) == 0 && fread(&count, 4, 1, f) == 1) {
                if (count != tex_manifest_.size()) { fclose(f); return false; }
                tex_info_.resize(count);
                for (uint32_t i = 0; i < count; ++i) {
                    uint8_t rec[4];
                    if (fread(rec, 1, 4, f) != 4) break;
                    tex_info_[i] = rec[0] | (static_cast<uint32_t>(rec[1]) << 8) | (uint32_t(rec[2]) << 16);
                }
            }
            fclose(f);
        }
    }

    std::vector<uint8_t> zbin = readMaybeObfuscatedFile(p + "/script.zbin");
    if (zbin.empty()) {
        logLine("[vm] script.zbin missing");
        return false;
    }
    size_t zo = 0;
    auto zread = [&](void* dst, size_t n) -> bool {
        if (zo + n > zbin.size()) return false;
        std::memcpy(dst, zbin.data() + zo, n);
        zo += n;
        return true;
    };
    auto zstr = [&](std::string& out) -> bool {
        uint16_t len = 0;
        if (!zread(&len, 2)) return false;
        out.assign(len, '\0');
        if (len > 0 && !zread(&out[0], len)) return false;
        return true;
    };
    char magic[4];
    uint32_t ver = 0, n_ch = 0, n_inst = 0, n_tags = 0, n_anims = 0, n_frames = 0, n_gallery = 0, n_named = 0;
    if (!zread(magic, 4) || std::memcmp(magic, "ZBIN", 4) != 0 || !zread(&ver, 4) || ver != 2 ||
        !zread(&n_ch, 4) || !zread(&n_inst, 4) || !zread(&n_tags, 4) ||
        !zread(&n_anims, 4) || !zread(&n_frames, 4) || !zread(&n_gallery, 4) ||
        !zread(&n_named, 4)) {
        logLine("[vm] bad zbin header");
        return false;
    }
    for (uint32_t i = 0; i < n_ch; ++i) {
        uint32_t cpc = 0;
        std::string nm;
        if (!zread(&cpc, 4) || !zstr(nm)) break;
        chapter_pcs_.push_back(cpc);
        chapter_names_.push_back(nm);
    }
    for (uint32_t i = 0; i < n_tags; ++i) {
        std::string t;
        if (!zstr(t)) break;
    }
    for (uint32_t i = 0; i < n_named; ++i) {
        std::string nm;
        uint32_t tid = kNoTex;
        if (!zstr(nm) || !zread(&tid, 4)) break;
        named_tex_[nm] = tid;
    }
    anims_.resize(n_anims);
    for (uint32_t i = 0; i < n_anims; ++i) {
        uint8_t rec[8];
        if (!zread(rec, 8)) break;
        memcpy(&anims_[i].first, rec + 0, 4);
        memcpy(&anims_[i].count, rec + 4, 2);
        anims_[i].loop = rec[6] != 0;
    }
    anim_frames_.resize(n_frames);
    for (uint32_t i = 0; i < n_frames; ++i) {
        uint8_t rec[8];
        if (!zread(rec, 8)) break;
        memcpy(&anim_frames_[i].tex, rec + 0, 4);
        memcpy(&anim_frames_[i].dur_ms, rec + 4, 2);
    }
    gallery_.entries.resize(n_gallery);
    for (uint32_t i = 0; i < n_gallery; ++i) {
        uint32_t tex = kNoTex, thumb = kNoTex;
        if (!zread(&tex, 4) || !zread(&thumb, 4)) break;
        gallery_.entries[i].tex = tex;
        gallery_.entries[i].thumb = thumb;
    }
    code_.resize(n_inst);
    for (uint32_t i = 0; i < n_inst; ++i) {
        uint8_t rec[12];
        if (!zread(rec, 12)) {
            return false;
        }
        ScriptInstruction& ins = code_[i];
        ins.op = static_cast<OpCode>(rec[0]);
        ins.flags = rec[1];
        memcpy(&ins.arg0, rec + 2, 2);
        memcpy(&ins.arg1, rec + 4, 4);
        memcpy(&ins.arg2, rec + 8, 4);
        if (ins.op == OpCode::SAY && (ins.arg1 >= en_lines_.size() || ins.arg0 >= speakers_en_.size())) return false;
    }

    gallery_.thumb_paths = thumb_manifest_;
    seen_.assign(gallery_.entries.size(), 0);
    gallery_.unlocked.assign(gallery_.entries.size(), 0);
    loadProgress();

    if (renderer_) {
        renderer_->setManifests(tex_manifest_, thumb_manifest_);
        renderer_->setLineTables(&en_lines_, &zh_lines_);
        for (const auto& kv : named_tex_) renderer_->setNamedTexture(kv.first, kv.second);
    }
    if (audio_) audio_->setManifest(snd_manifest_);

    state_.gallery_total = static_cast<int>(gallery_.entries.size());
    if (!gallery_.entries.empty()) state_.gallery_tex_id = gallery_.entries[0].tex;
    refreshSlotStatus();
    restart();
    loadSettings();
    read_bits_.assign((code_.size()+7)/8, 0);
    loadJournal();
    logLine("[vm] ready: %u instructions, %u chapters, %u anims, %u gallery",
            static_cast<unsigned>(code_.size()), static_cast<unsigned>(chapter_pcs_.size()),
            static_cast<unsigned>(anims_.size()), static_cast<unsigned>(gallery_.entries.size()));
    return true;
}

void ScriptVM::shutdown() {
    saveProgress();
    code_.clear();
    backlog_.clear();
    state_.nvl_lines.clear();
}

void ScriptVM::restart() {
    if (state_.poem && audio_) audio_->stopSound(0);
    state_.poem = 0;
    state_.jammed = false;
    state_.date_str = kNoTex;
    state_.page = 0;
    state_.pages = 1;
    chapter_save_pending_ = false;
    state_.cur.clear();
    state_.prev.clear();
    state_.trans = TransType::None;
    state_.trans_t = 0.0f;
    state_.trans_dur = 0.0f;
    state_.speaker_en.clear();
    state_.speaker_zh.clear();
    state_.text_en.clear();
    state_.text_zh.clear();
    state_.text_centered = false;
    state_.waiting = false;
    state_.reveal_chars = 0.0f;
    state_.reveal_en_chars = 0.0f;
    state_.reveal_zh_chars = 0.0f;
    state_.reveal_done = true;
    state_.fast_skip = false;
    state_.nvl_visible = false;
    state_.nvl_alpha = 0.0f;
    state_.nvl_lines.clear();
    state_.window_visible = true;
    state_.window_alpha = 1.0f;
    state_.date_visible = false;
    state_.snow_mask = 0;
    state_.current_chapter = chapter_names_.empty() ? std::string("start") : chapter_names_[0];
    state_.current_bgm_name.clear();
    backlog_.clear();
    rollback_stack_.clear();
    pause_timer_ = 0.0f;
    pause_initial_dur_ = 0.0f;
    pause_hard_ = false;
    hard_pause_skip_armed_ = false;
    state_.hard_pause_skip_hint = false;
    auto_timer_ = 0.0f;
    waiting_for_input_ = false;
    snapshot_taken_ = false;
    ended_ = false;
    resetRevealState();
    say_base_pc_ = 0;
    pending_movie_id_ = kNoTex;
    say_no_wait_ = false;
    pc_ = chapter_pcs_.empty() ? 0 : chapter_pcs_[0];
    executeUntilWait();
}

float ScriptVM::baseCps() const {
    switch (state_.text_speed) {
        case 1:  return 25.0f;  // Slow
        case 2:  return 90.0f;  // Fast
        case 3:  return 0.0f;   // Instant
        default: return 45.0f;  // Standard
    }
}

void ScriptVM::resetRevealState() {
    events_en_.clear();
    events_zh_.clear();
    ev_en_idx_ = 0;
    ev_zh_idx_ = 0;
    float cps = baseCps();
    cps_en_ = cps;
    cps_zh_ = cps;
    wait_en_ = 0.0f;
    wait_zh_ = 0.0f;
}

void ScriptVM::snapshotScene() {
    if (snapshot_taken_) return;
    state_.prev = state_.cur;
    snapshot_taken_ = true;
}

void ScriptVM::startTransition(TransType t, float dur, bool horizontal) {
    if (!snapshot_taken_) state_.prev = state_.cur;
    state_.trans = t;
    state_.trans_t = 0.0f;
    state_.trans_dur = dur;
    state_.trans_h = horizontal;
    snapshot_taken_ = false;
}

void ScriptVM::layerShow(uint32_t tag, uint32_t tex, LayerKind kind, uint8_t pos, uint32_t anim, uint32_t str) {
    for (auto& l : state_.cur.layers) {
        if (l.tag == tag) {
            l.actor = actorFor(tex);
            l.tex = tex;
            l.kind = kind;
            l.pos = pos;
            l.anim = anim;
            l.str = str;
            l.anim_frame = 0;
            l.anim_t = 0.0f;
            return;
        }
    }
    Layer l;
    l.tag = tag;
    l.tex = tex;
    l.kind = kind;
    l.pos = pos;
    l.anim = anim;
    l.str = str;
    l.actor = actorFor(l.tex);
    state_.cur.layers.push_back(l);
}

Layer* ScriptVM::findLayer(uint32_t tag) {
    for (auto& l : state_.cur.layers) {
        if (l.tag == tag) return &l;
    }
    return nullptr;
}

void ScriptVM::layerHide(uint32_t tag) {
    auto& v = state_.cur.layers;
    v.erase(std::remove_if(v.begin(), v.end(), [tag](const Layer& l) { return l.tag == tag; }), v.end());
}

void ScriptVM::markSeen(uint32_t tex_id) {
    for (size_t i = 0; i < gallery_.entries.size(); ++i) {
        if (gallery_.entries[i].tex == tex_id) {
            if (!seen_[i]) {
                seen_[i] = 1;
                gallery_.unlocked[i] = 1;
            }
            return;
        }
    }
}

uint32_t ScriptVM::galleryTexAt(int idx) const {
    if (gallery_.entries.empty()) return kNoTex;
    int n = static_cast<int>(gallery_.entries.size());
    int w = ((idx % n) + n) % n;
    return gallery_.entries[w].tex;
}

void ScriptVM::scheduleLookahead() {
    if (!renderer_) return;
    uint32_t end = std::min<uint32_t>(pc_ + 24, static_cast<uint32_t>(code_.size()));
    for (uint32_t i = pc_; i < end; ++i) {
        const auto& ins = code_[i];
        if (ins.op != OpCode::SHOW && ins.op != OpCode::SCENE) continue;
        if (ins.flags & 1) continue; // text layer
        if (ins.flags & 2) {
            if (ins.arg1 < anims_.size()) {
                const AnimDef& a = anims_[ins.arg1];
                for (uint16_t k = 0; k < a.count && k < 4; ++k) {
                    if (static_cast<size_t>(a.first) + k < anim_frames_.size())
                        renderer_->preloadTextureAsync(anim_frames_[a.first + k].tex);
                }
            }
        } else if (ins.arg1 != kNoTex) {
            renderer_->preloadTextureAsync(ins.arg1);
        }
    }
}

void ScriptVM::updateAnimations(Scene& sc, float dt) {
    for (auto& l : sc.layers) {
        if (l.anim == kNoTex || l.anim >= anims_.size()) continue;
        const AnimDef& a = anims_[l.anim];
        if (a.count == 0 || a.first >= anim_frames_.size()) continue;
        const uint32_t avail = std::min<uint32_t>(a.count, static_cast<uint32_t>(anim_frames_.size() - a.first));
        if (avail == 0) continue;
        if (l.anim_frame >= avail) l.anim_frame = 0;
        l.anim_t += dt;
        for (int guard = 0; guard < 8; ++guard) {
            const AnimFrame& fr = anim_frames_[a.first + l.anim_frame];
            float dur = static_cast<float>(fr.dur_ms) / 1000.0f;
            if (l.anim_t < dur) break;
            l.anim_t -= dur;
            if (static_cast<uint32_t>(l.anim_frame) + 1 < avail) {
                l.anim_frame++;
            } else if (a.loop) {
                l.anim_frame = 0;
            } else {
                l.anim_t = 0.0f;
                break;
            }
        }
        l.tex = anim_frames_[a.first + l.anim_frame].tex;
    }
}

void ScriptVM::pushBacklog(uint32_t line_idx, uint32_t speaker_idx) {
    if (backlog_.size() >= 120) backlog_.erase(backlog_.begin());
    BilingualLine line;
    line.id_hash = line_idx;
    line.speaker_en = speakers_en_.get(speaker_idx);
    line.speaker_zh = speakers_zh_.get(speaker_idx);
    line.text_en = en_lines_.get(line_idx);
    line.text_zh = zh_lines_.get(line_idx);
    backlog_.push_back(std::move(line));
}

void ScriptVM::showToast(const std::string& msg, float sec) {
    state_.toast_msg = msg;
    state_.toast_timer = sec;
}

void ScriptVM::handleSay(const ScriptInstruction& ins, uint32_t pc_index, bool silent) {
    const uint32_t spk = ins.arg0;
    const uint32_t str = ins.arg1;
    const bool extend = (ins.flags & kSayFlagExtend) != 0;
    const bool newline = (ins.flags & kSayFlagNewline) != 0;
    static const std::string kNoNw = "{nw}";
    bool no_wait = (ins.flags & kSayFlagNoWait) != 0;
    const std::string& raw_en = en_lines_.get(str);
    const std::string& raw_zh = zh_lines_.get(str);
    if (raw_en.find(kNoNw) != std::string::npos || raw_zh.find(kNoNw) != std::string::npos)
        no_wait = true;

    std::string clean_en, clean_zh;
    std::vector<TextEvent> ev_en, ev_zh;
    parseTimedText(raw_en, clean_en, ev_en);
    parseTimedText(raw_zh, clean_zh, ev_zh);

    const size_t prev_en = utf8CharCount(state_.text_en);
    const size_t prev_zh = utf8CharCount(state_.text_zh);

    std::string prefix_en, prefix_zh;
    if (extend) {
        if (newline) {
            prefix_en = "\n";
            prefix_zh = "\n";
        } else {
            if (!state_.text_en.empty() && !endsWithSpace(state_.text_en) && !startsWithPunct(clean_en))
                prefix_en = " ";
            // Chinese intentionally never gains an inserted ASCII space.
        }
    }

    if (!extend) {
        say_base_pc_ = pc_index;
        state_.speaker_en = speakers_en_.get(spk);
        state_.speaker_zh = speakers_zh_.get(spk);
        state_.side_tex = (ins.arg2 < 0xFFFFu) ? ins.arg2 : kNoTex;
        state_.text_en = prefix_en + clean_en;
        state_.text_zh = prefix_zh + clean_zh;
        events_en_ = ev_en;
        events_zh_ = ev_zh;
    } else {
        if (state_.speaker_en.empty()) state_.speaker_en = speakers_en_.get(spk);
        if (state_.speaker_zh.empty()) state_.speaker_zh = speakers_zh_.get(spk);
        if (ins.arg2 < 0xFFFFu) state_.side_tex = ins.arg2;
        state_.text_en += prefix_en + clean_en;
        // A multilingual title can repeat the same translation on its second line.
        if (state_.text_centered && newline && visibleCaption(clean_zh) == visibleCaption(state_.text_zh)) {
            ev_zh.clear();
        } else {
            state_.text_zh += prefix_zh + clean_zh;
        }
        const uint32_t shift_en = static_cast<uint32_t>(prev_en + utf8CharCount(prefix_en));
        const uint32_t shift_zh = static_cast<uint32_t>(prev_zh + utf8CharCount(prefix_zh));
        events_en_.clear();
        events_zh_.clear();
        for (TextEvent e : ev_en) { e.char_offset += shift_en; events_en_.push_back(e); }
        for (TextEvent e : ev_zh) { e.char_offset += shift_zh; events_zh_.push_back(e); }
    }

    state_.text_centered = extend ? state_.text_centered : ((ins.flags & kSayFlagCentered) != 0);
    say_no_wait_ = no_wait; // {nw} applies only to the current fragment.

    // Match Ren'Py per-character NVL semantics: NVL characters (who == "n" / extend)
    // automatically show NVL mode, while any ADV / centered character automatically
    // exits NVL mode so normal dialogue can never get trapped without a textbox.
    const bool is_nvl = (ins.flags & kSayFlagNvl) != 0;
    if (!is_nvl) state_.window_visible = true; // window hide only lasts until the next SAY
    if (is_nvl) {
        state_.nvl_visible = true;
    } else if (state_.nvl_visible) {
        state_.nvl_visible = false;
        state_.nvl_alpha = 0.0f;
    }

    if (state_.nvl_visible) {
        if (extend && !state_.nvl_lines.empty()) {
            NvlLine& last = state_.nvl_lines.back();
            last.text_en += prefix_en + clean_en;
            last.text_zh += prefix_zh + clean_zh;
        } else {
            NvlLine ln;
            ln.speaker_en = speakers_en_.get(spk);
            ln.speaker_zh = speakers_zh_.get(spk);
            ln.text_en = prefix_en + clean_en;
            ln.text_zh = prefix_zh + clean_zh;
            state_.nvl_lines.push_back(ln);
        }
    }

    if (!silent) {
        if (extend && !backlog_.empty()) {
            // In-place merge: extend must never create a duplicate half-sentence.
            backlog_.back().text_en = state_.text_en;
            backlog_.back().text_zh = state_.text_zh;
        } else {
            if (backlog_.size() >= 120) backlog_.erase(backlog_.begin());
            BilingualLine line;
            line.id_hash = str;
            line.speaker_en = state_.speaker_en;
            line.speaker_zh = state_.speaker_zh;
            line.text_en = state_.text_en;
            line.text_zh = state_.text_zh;
            backlog_.push_back(std::move(line));
        }
        if (!extend) state_.page = 0;
        state_.pages = 1;
        state_.say_seq++;
        state_.reveal_en_chars = extend ? static_cast<float>(prev_en) : 0.0f;
        state_.reveal_zh_chars = extend ? static_cast<float>(prev_zh) : 0.0f;
        state_.reveal_chars = state_.text_en.empty() ? state_.reveal_zh_chars
                                                     : state_.reveal_en_chars;
        state_.reveal_done = false;
        ev_en_idx_ = 0;
        ev_zh_idx_ = 0;
        float cps = baseCps();
        cps_en_ = cps;
        cps_zh_ = cps;
        wait_en_ = 0.0f;
        wait_zh_ = 0.0f;
        if (cps <= 0.0f) {
            finishReveal();
        }
    }
}

uint32_t ScriptVM::findSayBase(uint32_t say_pc) const {
    if (code_.empty() || say_pc >= code_.size()) return 0;
    uint32_t i = say_pc;
    while (i > 0 && (code_[i].flags & kSayFlagExtend)) {
        auto p = i;
        while (p > 0 && code_[--p].op != OpCode::SAY) {}
        if (code_[p].op != OpCode::SAY) break;
        i = p;
    }
    return i;
}

void ScriptVM::rebuildExtendChain(uint32_t base_pc, uint32_t say_pc) {
    state_.text_en.clear();
    state_.text_zh.clear();
    state_.speaker_en.clear();
    state_.speaker_zh.clear();
    state_.nvl_lines.clear();
    backlog_.clear();
    resetRevealState();
    if (base_pc > say_pc || base_pc >= code_.size()) base_pc = say_pc;
    for (uint32_t i = base_pc; i <= say_pc && i < code_.size(); ++i) {
        if (code_[i].op == OpCode::SAY) handleSay(code_[i], i, true);
    }
    ended_ = false;
    say_no_wait_ = false;
    state_.reveal_en_chars = static_cast<float>(utf8CharCount(state_.text_en));
    state_.reveal_zh_chars = static_cast<float>(utf8CharCount(state_.text_zh));
    state_.reveal_chars = state_.text_en.empty() ? state_.reveal_zh_chars
                                                 : state_.reveal_en_chars;
    state_.reveal_done = true;
    state_.say_seq++;
    state_.page = 0;
    state_.pages = 1;
    ev_en_idx_ = events_en_.size();
    ev_zh_idx_ = events_zh_.size();
    wait_en_ = 0.0f;
    wait_zh_ = 0.0f;
    if (!state_.text_en.empty() || !state_.text_zh.empty()) {
        BilingualLine line;
        line.id_hash = (say_pc < code_.size() && code_[say_pc].op == OpCode::SAY)
                           ? code_[say_pc].arg1 : 0;
        line.speaker_en = state_.speaker_en;
        line.speaker_zh = state_.speaker_zh;
        line.text_en = state_.text_en;
        line.text_zh = state_.text_zh;
        backlog_.push_back(std::move(line));
    }
}

void ScriptVM::executeUntilWait() {
    while (pc_ < code_.size()) {
        const ScriptInstruction ins = code_[pc_++];
        if (pc_ > max_pc_) max_pc_ = pc_;
        switch (ins.op) {
            case OpCode::LABEL:
                for (size_t c = 0; c < chapter_pcs_.size(); ++c)
                    if (pc_ - 1 == chapter_pcs_[c]) {
                        state_.current_chapter = chapter_names_[c];
                        chapter_save_pending_ = c != 0;
                    }
                break;

            case OpCode::SAY: {
                handleSay(ins, pc_ - 1, false);
                if (chapter_save_pending_) {
                    chapter_save_pending_ = false;
                    if (!saveSlot(kAuto)) logLine("[save] chapter save failed");
                }
                waiting_for_input_ = true;
                state_.waiting = true;
                snapshot_taken_ = false;

                RollbackSnapshot snap;
                snap.pc = pc_ - 1;
                snap.say_base_pc = say_base_pc_;
                snap.cur = state_.cur;
                snap.bgm_id = audio_ ? audio_->currentMusic() : kNoTex;
                snap.current_bgm_name = state_.current_bgm_name;
                snap.current_chapter = state_.current_chapter;
                snap.side_tex = state_.side_tex;
                snap.snow_mask = state_.snow_mask;
                snap.nvl_visible = state_.nvl_visible;
                snap.nvl_lines = state_.nvl_lines;
                snap.window_visible = state_.window_visible;
                snap.date_visible = state_.date_visible;
                snap.date_str = state_.date_str;
                snap.speaker_en = state_.speaker_en;
                snap.speaker_zh = state_.speaker_zh;
                snap.text_en = state_.text_en;
                snap.text_zh = state_.text_zh;
                snap.text_centered = state_.text_centered;
                snap.backlog_count = backlog_.size();
                if ((ins.flags & kSayFlagExtend) != 0 && !rollback_stack_.empty()) {
                    rollback_stack_.back() = std::move(snap);
                } else {
                    if (rollback_stack_.size() >= kMaxRollback) rollback_stack_.pop_front();
                    rollback_stack_.push_back(std::move(snap));
                }

                scheduleLookahead();
                return;
            }

            case OpCode::SCENE: {
                snapshotScene();
                state_.cur.clear();
                state_.cur.bg_white = (ins.flags & 1) != 0;
                state_.side_tex = kNoTex;
                if (ins.arg1 != kNoTex) {
                    LayerKind kind = (ins.flags & 4) ? LayerKind::Full : LayerKind::Sprite;
                    bool is_anim = (ins.flags & 2) != 0;
                    layerShow(ins.arg2, is_anim ? kNoTex : ins.arg1, kind, 0, is_anim ? ins.arg1 : kNoTex, kNoTex);
                    Layer* l = findLayer(ins.arg2);
                    if (l && is_anim && ins.arg1 < anims_.size()) {
                        const AnimDef& a = anims_[ins.arg1];
                        if (a.first < anim_frames_.size()) {
                            uint32_t avail = std::min<uint32_t>(a.count, static_cast<uint32_t>(anim_frames_.size() - a.first));
                            if (avail > 0) l->tex = anim_frames_[a.first].tex;
                        }
                    }
                    if (l && kind == LayerKind::Full) markSeen(l->tex);
                }
                break;
            }

            case OpCode::SHOW: {
                snapshotScene();
                if (ins.flags & 1) {
                    const auto& caption = en_lines_.get(ins.arg1);
                    if (caption.find("[JAMMED SIGNAL") == 0)
                        state_.jammed = caption.find(": END") == std::string::npos;
                    if (state_.poem) state_.poem_text = ins.arg1;
                    layerShow(ins.arg2, kNoTex, LayerKind::Text, 0, kNoTex, ins.arg1);
                } else if (ins.flags & 2) {
                    LayerKind kind = (ins.flags & 8) ? LayerKind::Sprite : LayerKind::Full;
                    layerShow(ins.arg2, kNoTex, kind, static_cast<uint8_t>(ins.arg0), ins.arg1, kNoTex);
                    Layer* l = findLayer(ins.arg2);
                    if (l && ins.arg1 < anims_.size()) {
                        const AnimDef& a = anims_[ins.arg1];
                        if (a.first < anim_frames_.size()) {
                            uint32_t avail = std::min<uint32_t>(a.count, static_cast<uint32_t>(anim_frames_.size() - a.first));
                            if (avail > 0) {
                                l->tex = anim_frames_[a.first].tex;
                                if (renderer_) {
                                    for (uint32_t k = 0; k < avail && k < 6; ++k) {
                                        renderer_->preloadTextureAsync(anim_frames_[a.first + k].tex);
                                    }
                                }
                            }
                        }
                    }
                } else {
                    LayerKind kind = (ins.flags & 4) ? LayerKind::Full : LayerKind::Sprite;
                    layerShow(ins.arg2, ins.arg1, kind, static_cast<uint8_t>(ins.arg0), kNoTex, kNoTex);
                    if (kind == LayerKind::Full) markSeen(ins.arg1);
                }
                if (Layer* l = findLayer(ins.arg2)) l->shaking = (ins.flags & 16) != 0;
                break;
            }

            case OpCode::HIDE:
                snapshotScene();
                layerHide(ins.arg2);
                break;

            case OpCode::PLAY_MUSIC:
                if (audio_ && ins.arg1 != kNoTex) {
                    if (audio_->playMusic(ins.arg1, ins.arg2, (ins.flags & 1) != 0)) {
                        state_.current_bgm_name = audio_->trackName(ins.arg1);
                    } else {
                        state_.current_bgm_name.clear();
                    }
                }
                break;

            case OpCode::STOP_MUSIC:
                if (audio_) audio_->stopMusic(ins.arg1);
                state_.current_bgm_name.clear();
                break;

            case OpCode::PLAY_SOUND:
                if (ins.arg1 < snd_manifest_.size()) {
                    const auto& name = snd_manifest_[ins.arg1];
                    if (name.find("voice_poem") != std::string::npos) {
                        state_.poem = name.find("poem1") != std::string::npos ? 1 : 2;
                        state_.poem_seconds = 0;
                        state_.poem_text = kNoTex;
                    }
                    if (audio_) audio_->playSound(ins.arg1);
                }
                break;

            case OpCode::STOP_SOUND:
                state_.poem = 0;
                if (audio_) audio_->stopSound(ins.arg1);
                break;

            case OpCode::WITH_TRANS: {
                const TransType tt = static_cast<TransType>(ins.arg0);
                startTransition(tt, static_cast<float>(ins.arg1) / 1000.0f, (ins.flags & 1) != 0);
                const bool next_is_say = (pc_ < code_.size() && code_[pc_].op == OpCode::SAY);
                if (tt == TransType::Hold || !next_is_say) {
                    trans_blocking_ = true;
                    return;
                }
                break;
            }

            case OpCode::JUMP:
                if (ins.arg1 < code_.size()) pc_ = ins.arg1;
                break;

            case OpCode::DATE_SHOW:
                state_.date_visible = true;
                state_.date_str = ins.arg1;
                break;

            case OpCode::DATE_HIDE:
                state_.date_visible = false;
                break;

            case OpCode::SNOW_EFFECT: {
                if (ins.arg0 < 1 || ins.arg0 > 8) break;
                uint8_t bit = static_cast<uint8_t>(1u << (ins.arg0 - 1));
                if (ins.arg1) state_.snow_mask |= bit;
                else state_.snow_mask &= static_cast<uint8_t>(~bit);
                break;
            }

            case OpCode::PAUSE:
                pause_timer_ = static_cast<float>(ins.arg1) / 1000.0f;
                pause_hard_ = (ins.flags & 1) != 0;
                if (pause_timer_ > 30.0f) pause_timer_ = 30.0f;
                pause_initial_dur_ = pause_timer_;
                hard_pause_skip_armed_ = false;
                state_.hard_pause_skip_hint = false;
                state_.side_tex = kNoTex;
                snapshot_taken_ = false;
                return;

            case OpCode::WINDOW:
                state_.window_visible = (ins.arg0 != 0);
                break;

            case OpCode::NVL_CLEAR:
                state_.nvl_lines.clear();
                break;

            case OpCode::NVL_SHOW:
                state_.nvl_visible = true;
                break;

            case OpCode::NVL_HIDE:
                state_.nvl_visible = false;
                break;

            case OpCode::MOVIE:
                // The app layer polls pendingMovieId(); the VM pauses here.
                pending_movie_id_ = ins.arg1;
                waiting_for_input_ = true;
                state_.waiting = true;
                return;

            case OpCode::END_GAME:
                ended_ = true;
                if (!state_.cleared) {
                    state_.cleared = true;
                    if (!saveSettings()) logLine("[settings] clear flag write failed");
                }
                pending_movie_id_ = kNoTex;
                waiting_for_input_ = true;
                state_.waiting = true;
                saveProgress();
                return;

            default:
                break;
        }
    }
    ended_ = true;
    waiting_for_input_ = true;
    state_.waiting = true;
}

bool ScriptVM::previousPage() {
    if (!waiting_for_input_ || !state_.page) return false;
    --state_.page;
    state_.auto_play = false;
    auto_timer_ = 0;
    say_no_wait_ = false;
    return true;
}

void ScriptVM::advance(bool force_skip) {
    if (state_.trans != TransType::None) {
        state_.trans_t = state_.trans_dur;
        state_.trans = TransType::None;
        if (trans_blocking_) {
            trans_blocking_ = false;
            executeUntilWait();
        }
        return;
    }
    if (pause_timer_ > 0.0f) {
        if (pause_hard_ && !force_skip) {
            state_.hard_pause_skip_hint = true;
            return;
        }
        pause_timer_ = 0.0f;
        pause_initial_dur_ = 0.0f;
        pause_hard_ = false;
        hard_pause_skip_armed_ = false;
        state_.hard_pause_skip_hint = false;
        executeUntilWait();
        return;
    }
    if (waiting_for_input_ && !state_.reveal_done) {
        finishReveal();
        return;
    }
    if (!force_skip && waiting_for_input_ && state_.page + 1 < state_.pages) {
        ++state_.page;
        auto_timer_ = 0;
        return;
    }
    // Centered dialogue ends at dismissal, even when SHOW/PAUSE follows without WINDOW HIDE.
    if (state_.text_centered && !(pc_ < code_.size() && code_[pc_].op == OpCode::SAY &&
                                  (code_[pc_].flags & kSayFlagExtend))) {
        state_.text_centered = false;
        state_.text_en.clear();
        state_.text_zh.clear();
        state_.page = 0;
        state_.pages = 1;
        ++state_.say_seq;
    }
    say_no_wait_ = false;
    pending_movie_id_ = kNoTex;
    waiting_for_input_ = false;
    state_.waiting = false;
    auto_timer_ = 0.0f;
    executeUntilWait();
}

bool ScriptVM::skipTransition() {
    if (state_.trans == TransType::None) return false;
    advance(); // also resume the script after a blocking WITH
    return true;
}

void ScriptVM::finishReveal() {
    state_.reveal_en_chars = static_cast<float>(utf8CharCount(state_.text_en));
    state_.reveal_zh_chars = static_cast<float>(utf8CharCount(state_.text_zh));
    state_.reveal_chars = state_.text_en.empty() ? state_.reveal_zh_chars
                                                 : state_.reveal_en_chars;
    ev_en_idx_ = events_en_.size();
    ev_zh_idx_ = events_zh_.size();
    wait_en_ = 0.0f;
    wait_zh_ = 0.0f;
    state_.reveal_done = true;
}

void ScriptVM::update(float dt) {
    if (state_.poem) state_.poem_seconds += dt;
    const bool already_revealed = state_.reveal_done;
    // Independent EN/ZH typewriter tracks, driven by inline {cps}/{w} events.
    if (!state_.reveal_done && waiting_for_input_) {
        const size_t total_en = utf8CharCount(state_.text_en);
        const size_t total_zh = utf8CharCount(state_.text_zh);
        const float bcps = baseCps();
        stepTrack(events_en_, ev_en_idx_, cps_en_, wait_en_, state_.reveal_en_chars, total_en, dt, bcps);
        stepTrack(events_zh_, ev_zh_idx_, cps_zh_, wait_zh_, state_.reveal_zh_chars, total_zh, dt, bcps);
        state_.reveal_chars = state_.text_en.empty() ? state_.reveal_zh_chars
                                                     : state_.reveal_en_chars;
        const bool en_done = state_.reveal_en_chars >= static_cast<float>(total_en);
        const bool zh_done = state_.reveal_zh_chars >= static_cast<float>(total_zh);
        if (en_done && zh_done && wait_en_ <= 0.0f && wait_zh_ <= 0.0f) {
            state_.reveal_en_chars = static_cast<float>(total_en);
            state_.reveal_zh_chars = static_cast<float>(total_zh);
            state_.reveal_done = true;
        }
    }
    if (state_.toast_timer > 0.0f) {
        state_.toast_timer -= dt;
        if (state_.toast_timer < 0.0f) state_.toast_timer = 0.0f;
    }
    float wt = state_.window_visible ? 1.0f : 0.0f;
    if (state_.window_alpha != wt) {
        float d = dt * 5.0f;
        state_.window_alpha = (state_.window_alpha < wt) ? std::min(wt, state_.window_alpha + d)
                                                         : std::max(wt, state_.window_alpha - d);
    }
    float nt = state_.nvl_visible ? 1.0f : 0.0f;
    if (state_.nvl_alpha != nt) {
        float d = dt * 5.0f;
        state_.nvl_alpha = (state_.nvl_alpha < nt) ? std::min(nt, state_.nvl_alpha + d)
                                                   : std::max(nt, state_.nvl_alpha - d);
    }
    if (state_.trans != TransType::None) {
        state_.trans_t += dt;
        if (state_.trans_t >= state_.trans_dur) {
            state_.trans = TransType::None;
            state_.trans_t = 0.0f;
            if (trans_blocking_) {
                trans_blocking_ = false;
                executeUntilWait();
            }
        }
    }
    updateAnimations(state_.cur, dt);

    if (pause_timer_ > 0.0f) {
        pause_timer_ -= dt;
        if (pause_timer_ <= 0.0f) {
            pause_timer_ = 0.0f;
            pause_initial_dur_ = 0.0f;
            pause_hard_ = false;
            hard_pause_skip_armed_ = false;
            state_.hard_pause_skip_hint = false;
            executeUntilWait();
        }
        return;
    }

    // {nw}: seamlessly chain into the next line as soon as reveal completes.
    // Allow the renderer to measure the last revealed glyph before advancing.
    if (say_no_wait_ && waiting_for_input_ && already_revealed && state_.reveal_done &&
        state_.trans == TransType::None && !state_.show_menu && !state_.show_backlog) {
        advance();
        return;
    }

    if (state_.auto_play && waiting_for_input_ && state_.reveal_done &&
        !state_.show_menu && !state_.show_backlog) {
        auto_timer_ += dt;
        if (auto_timer_ >= state_.auto_delay) advance();
    }
}

void ScriptVM::jumpToChapter(uint32_t chapter_idx) {
    if (chapter_idx >= chapter_pcs_.size()) return;
    pc_ = chapter_pcs_[chapter_idx];
    state_.current_chapter = chapter_names_[chapter_idx];
    if (state_.poem && audio_) audio_->stopSound(0);
    state_.poem = 0;
    state_.jammed = false;
    state_.date_str = kNoTex;
    state_.page = 0;
    state_.pages = 1;
    chapter_save_pending_ = false;
    state_.cur.clear();
    state_.prev.clear();
    state_.nvl_lines.clear();
    rollback_stack_.clear();
    state_.nvl_visible = false;
    state_.nvl_alpha = 0.0f;
    state_.window_visible = true;
    state_.snow_mask = 0;
    state_.date_visible = false;
    state_.trans = TransType::None;
    state_.side_tex = kNoTex;
    trans_blocking_ = false;
    waiting_for_input_ = false;
    pause_timer_ = 0.0f;
    pause_initial_dur_ = 0.0f;
    pause_hard_ = false;
    hard_pause_skip_armed_ = false;
    state_.hard_pause_skip_hint = false;
    snapshot_taken_ = false;
    ended_ = false;
    executeUntilWait();
}

// ---------------------------------------------------------------------------
// saves
// ---------------------------------------------------------------------------
void ScriptVM::refreshSlotStatus() {
    for (int s = 0; s <= kAuto; ++s) {
        std::vector<uint8_t> buf;
        if (!readWholeFile(slotPath(save_root_, s), buf)) {
            state_.slot_exists[s] = false;
            continue;
        }
        SaveSlotData hdr{};
        size_t lc = 0;
        state_.slot_exists[s] = (validateSaveBuffer(buf, hdr, lc) == SaveValidation::Valid);
    }
}

SlotInfo ScriptVM::slotInfo(int slot) const {
    SlotInfo info;
    std::vector<uint8_t> buf;
    if (!readWholeFile(slotPath(save_root_, slot), buf)) return info;
    SaveSlotData hdr{};
    size_t lc = 0;
    SaveValidation v = validateSaveBuffer(buf, hdr, lc);
    if (v == SaveValidation::Valid) {
        info.exists = true;
        hdr.preview[sizeof(hdr.preview) - 1] = 0;
        info.preview = hdr.preview;
        info.timestamp = hdr.timestamp;
        for (size_t c = 0; c < chapter_pcs_.size(); ++c)
            if (hdr.pc >= chapter_pcs_[c]) info.chapter = c + 1;
        for (size_t i = 0; i < lc; ++i) {
            const auto* layer = buf.data() + sizeof(hdr) + i*kLayerRecordBytes;
            uint32_t tex;
            memcpy(&tex, layer + 4, sizeof(tex));
            if (layer[16] == uint8_t(LayerKind::Full) && tex < tex_manifest_.size()) info.tex_id = tex;
        }
    } else if (v == SaveValidation::Corrupted) {
        info.corrupted = true;
    }
    return info;
}

bool ScriptVM::hasAnySave() const {
    for (int s = 0; s <= kAuto; ++s) {
        if (state_.slot_exists[s]) return true;
    }
    return false;
}

bool ScriptVM::saveSlot(int slot) {
    ensureSaveDirs(save_root_);
    std::string path = slotPath(save_root_, slot);

    SaveSlotData hdr{};
    hdr.magic = kSaveMagic;
    hdr.version = kSaveVersionV3;
    hdr.pc = (pc_ > 0) ? (pc_ - 1) : 0;
    const uint32_t layer_count = std::min<uint32_t>(
        static_cast<uint32_t>(state_.cur.layers.size()), kMaxSaveLayers);
    hdr.layer_count = layer_count;
    hdr.bgm_id = audio_ ? audio_->currentMusic() : kNoTex;
    hdr.lang_mode = static_cast<uint8_t>(state_.lang_mode);
    hdr.subtitle_dock = static_cast<uint8_t>(state_.subtitle_dock);
    hdr.snow_mask = state_.snow_mask;
    hdr.nvl_visible = state_.nvl_visible ? 1 : 0;
    hdr.window_visible = state_.window_visible ? 1 : 0;
    hdr.date_visible = state_.date_visible ? 1 : 0;
    hdr.date_str = static_cast<uint16_t>(state_.date_str);
    hdr.timestamp = static_cast<uint64_t>(time(nullptr));
    std::string prev = utf8Truncate(state_.text_en, sizeof(hdr.preview) - 1);
    memcpy(hdr.preview, prev.c_str(), prev.size());

    std::vector<uint8_t> data(sizeof(hdr) + static_cast<size_t>(layer_count) * kLayerRecordBytes + 4);
    memcpy(data.data(), &hdr, sizeof(hdr));
    size_t off = sizeof(hdr);
    for (uint32_t i = 0; i < layer_count; ++i) {
        const Layer& l = state_.cur.layers[i];
        uint32_t rec[4] = {l.tag, l.tex, l.anim, l.str};
        uint8_t tail[4] = {static_cast<uint8_t>(l.kind), l.pos, 0, 0};
        memcpy(data.data() + off, rec, sizeof(rec));
        off += sizeof(rec);
        memcpy(data.data() + off, tail, sizeof(tail));
        off += sizeof(tail);
    }
    uint32_t crc = crc32Update(0, data.data(), data.size() - sizeof(uint32_t));
    memcpy(data.data() + data.size() - sizeof(uint32_t), &crc, sizeof(crc));
    if (!commitSaveFile(path, data)) return false;

    if (slot >= 0 && slot <= kAuto) state_.slot_exists[slot] = true;
    saveProgress();
    return true;
}

bool ScriptVM::loadSlot(int slot) {
    std::vector<uint8_t> buf;
    if (!readWholeFile(slotPath(save_root_, slot), buf)) return false;
    SaveSlotData hdr{};
    size_t layer_count = 0;
    if (validateSaveBuffer(buf, hdr, layer_count) != SaveValidation::Valid) return false;

    if (hdr.pc >= code_.size()) return false;
    if (state_.poem && audio_) audio_->stopSound(0);
    state_.poem = 0;
    state_.jammed = false;
    chapter_save_pending_ = false;

    state_.current_bgm_name.clear();
    // Validation (including the v3 CRC32) is complete: only now replace the scene.
    state_.cur.clear();
    size_t off = sizeof(hdr);
    for (size_t i = 0; i < layer_count; ++i) {
        uint32_t rec[4];
        uint8_t tail[4];
        memcpy(rec, buf.data() + off, sizeof(rec));
        off += sizeof(rec);
        memcpy(tail, buf.data() + off, sizeof(tail));
        off += sizeof(tail);
        Layer l;
        l.tag = rec[0];
        l.tex = rec[1];
        l.anim = rec[2];
        l.str = rec[3];
        l.kind = (tail[0] <= 2) ? static_cast<LayerKind>(tail[0]) : LayerKind::Full;
        l.pos = (tail[1] <= 2) ? tail[1] : 0;
        l.actor = actorFor(l.tex);
        state_.cur.layers.push_back(l);
    }

    pc_ = (hdr.pc < code_.size()) ? hdr.pc : 0;
    for (size_t c = 0; c < chapter_pcs_.size(); ++c)
        if (pc_ >= chapter_pcs_[c]) state_.current_chapter = chapter_names_[c];
    state_.prev = state_.cur;
    state_.trans = TransType::None;
    // Clamp persisted enums safely (B-10): corrupted/legacy values fall back cleanly.
    state_.lang_mode = (hdr.lang_mode <= 2) ? static_cast<LangMode>(hdr.lang_mode) : LangMode::BILINGUAL;
    state_.subtitle_dock = (hdr.subtitle_dock <= 1) ? static_cast<SubtitleDock>(hdr.subtitle_dock) : SubtitleDock::TOP_SCREEN;
    state_.snow_mask = hdr.snow_mask;
    state_.nvl_visible = hdr.nvl_visible != 0;
    state_.nvl_alpha = state_.nvl_visible ? 1.0f : 0.0f;
    state_.window_visible = hdr.window_visible != 0;
    state_.window_alpha = state_.window_visible ? 1.0f : 0.0f;
    state_.reset_meter = true;
    state_.date_visible = hdr.date_visible && hdr.date_str < 7;
    state_.date_str = (hdr.date_str < 7) ? hdr.date_str : kNoTex;
    state_.nvl_lines.clear();
    rollback_stack_.clear();
    state_.text_en.clear();
    state_.text_zh.clear();
    waiting_for_input_ = false;
    pause_timer_ = 0.0f;
    pause_initial_dur_ = 0.0f;
    pause_hard_ = false;
    hard_pause_skip_armed_ = false;
    state_.hard_pause_skip_hint = false;
    snapshot_taken_ = false;
    say_no_wait_ = false;
    ended_ = false;
    if (audio_ && hdr.bgm_id == kNoTex) {
        audio_->stopMusic(0);
        state_.current_bgm_name.clear();
    } else if (audio_) {
        if (audio_->playMusic(hdr.bgm_id, 400, true)) {
            state_.current_bgm_name = audio_->trackName(hdr.bgm_id);
        } else {
            state_.current_bgm_name.clear();
        }
    }
    state_.page = 0;
    state_.pages = 1;
    if (pc_ < code_.size() && code_[pc_].op == OpCode::SAY && (code_[pc_].flags & kSayFlagExtend)) {
        say_base_pc_ = findSayBase(pc_);
        rebuildExtendChain(say_base_pc_, pc_);
        ++pc_;
        waiting_for_input_ = state_.waiting = true;
    } else executeUntilWait();
    return true;
}

void ScriptVM::loadProgress() {
    FILE* f = fopen((save_root_ + "/progress.bin").c_str(), "rb");
    if (!f) return;
    uint32_t magic = 0, ver = 0, count = 0;
    if (fread(&magic, 4, 1, f) == 1 && magic == kProgMagic && fread(&ver, 4, 1, f) == 1 && ver == 1 &&
        fread(&max_pc_, 4, 1, f) == 1 && fread(&count, 4, 1, f) == 1) {
        for (uint32_t i = 0; i < count && i < seen_.size(); ++i) {
            uint8_t b = 0;
            if (fread(&b, 1, 1, f) != 1) break;
            seen_[i] = b;
            gallery_.unlocked[i] = b;
        }
    }
    fclose(f);
}

void ScriptVM::saveProgress() {
    ensureSaveDirs(save_root_);
    std::string prog_path = save_root_ + "/progress.bin";
    std::string tmp_path = prog_path + ".tmp";
    FILE* f = fopen(tmp_path.c_str(), "wb");
    if (!f) return;
    uint32_t magic = kProgMagic, ver = 1, count = static_cast<uint32_t>(seen_.size());
    bool ok = fwrite(&magic, 4, 1, f) == 1;
    ok = ok && fwrite(&ver, 4, 1, f) == 1;
    ok = ok && fwrite(&max_pc_, 4, 1, f) == 1;
    ok = ok && fwrite(&count, 4, 1, f) == 1;
    for (uint8_t b : seen_) {
        if (fwrite(&b, 1, 1, f) != 1) { ok = false; break; }
    }
    if (!ok || fflush(f) != 0) {
        fclose(f);
        remove(tmp_path.c_str());
        return;
    }
    if (fclose(f) != 0) {
        remove(tmp_path.c_str());
        return;
    }
    remove(prog_path.c_str());
    if (rename(tmp_path.c_str(), prog_path.c_str()) != 0) {
        remove(tmp_path.c_str());
    }
}

bool ScriptVM::hasDialogueBox() const {
    return waiting_for_input_ && !ended_ && (state_.window_visible || state_.nvl_visible) &&
           (!state_.text_en.empty() || !state_.text_zh.empty() || state_.nvl_visible);
}

void ScriptVM::applyRollbackSnapshot(const RollbackSnapshot& snap) {
    pc_ = (snap.pc + 1 <= code_.size()) ? (snap.pc + 1) : static_cast<uint32_t>(code_.size());
    say_base_pc_ = snap.say_base_pc;
    state_.cur = snap.cur;
    state_.prev = snap.cur;
    state_.trans = TransType::None;
    state_.trans_t = 0.0f;
    state_.trans_dur = 0.0f;
    trans_blocking_ = false;
    snapshot_taken_ = false;
    pause_timer_ = 0.0f;
    pause_initial_dur_ = 0.0f;
    pause_hard_ = false;
    hard_pause_skip_armed_ = false;
    state_.hard_pause_skip_hint = false;
    ended_ = false;
    pending_movie_id_ = kNoTex;

    state_.side_tex = snap.side_tex;
    state_.snow_mask = snap.snow_mask;
    state_.nvl_visible = snap.nvl_visible;
    state_.nvl_alpha = snap.nvl_visible ? 1.0f : 0.0f;
    state_.nvl_lines = snap.nvl_lines;
    state_.window_visible = snap.window_visible;
    state_.window_alpha = snap.window_visible ? 1.0f : 0.0f;
    state_.date_visible = snap.date_visible;
    state_.date_str = snap.date_str;
    state_.current_chapter = snap.current_chapter;
    state_.page = 0;
    state_.pages = 1;
    if (state_.poem && audio_) audio_->stopSound(0);
    state_.poem = 0;
    state_.jammed = false;
    chapter_save_pending_ = false;
    state_.speaker_en = snap.speaker_en;
    state_.speaker_zh = snap.speaker_zh;
    state_.text_en = snap.text_en;
    state_.text_zh = snap.text_zh;
    state_.text_centered = snap.text_centered;

    finishReveal();
    state_.say_seq++;
    waiting_for_input_ = true;
    state_.waiting = true;
    say_no_wait_ = false;
    auto_timer_ = 0.0f;

    if (audio_) {
        uint32_t cur_bgm = audio_->currentMusic();
        if (cur_bgm != snap.bgm_id) {
            if (snap.bgm_id == kNoTex) {
                audio_->stopMusic(200);
                state_.current_bgm_name.clear();
            } else if (audio_->playMusic(snap.bgm_id, 200, true)) {
                state_.current_bgm_name = audio_->trackName(snap.bgm_id);
            } else {
                state_.current_bgm_name.clear();
            }
        } else {
            state_.current_bgm_name = snap.current_bgm_name;
        }
    }

    if (snap.backlog_count > 0 && backlog_.size() > snap.backlog_count) {
        backlog_.resize(snap.backlog_count);
    }
    scheduleLookahead();
}

bool ScriptVM::rollback() {
    if (rollback_stack_.empty()) return false;
    // During post-dialogue cutscenes, pauses, or transitions, step back to the
    // immediately preceding dialogue line first without popping it.
    if (!waiting_for_input_ || pause_timer_ > 0.0f || state_.trans != TransType::None) {
        applyRollbackSnapshot(rollback_stack_.back());
        return true;
    }
    if (rollback_stack_.size() < 2) return false;
    rollback_stack_.pop_back();
    applyRollbackSnapshot(rollback_stack_.back());
    return true;
}

bool ScriptVM::jumpToBacklogOffset(int scroll_from_latest) {
    if (rollback_stack_.size() < 2 || scroll_from_latest <= 0) return false;
    int target = static_cast<int>(rollback_stack_.size()) - 1 - scroll_from_latest;
    if (target < 0 || target >= static_cast<int>(rollback_stack_.size()) - 1) return false;
    rollback_stack_.resize(static_cast<size_t>(target) + 1);
    applyRollbackSnapshot(rollback_stack_.back());
    return true;
}

bool ScriptVM::deleteSlot(int slot) {
    if (slot < 0 || slot > 12) return false;
    std::string path = slotPath(save_root_, slot);
    remove(path.c_str());
    remove((path + ".bak").c_str());
    remove((path + ".tmp").c_str());
    state_.slot_exists[slot] = false;
    return true;
}

uint32_t ScriptVM::findAudioBySubstring(const char* sub) const {
    for (size_t i = 0; i < snd_manifest_.size(); ++i) {
        if (snd_manifest_[i].find(sub) != std::string::npos) return static_cast<uint32_t>(i);
    }
    return kNoTex;
}

} // namespace zato
