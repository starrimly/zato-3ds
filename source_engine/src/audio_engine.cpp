#include "audio_engine.h"
#include <3ds.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace zato {

namespace {
constexpr int BGM_CH = 0;
// VideoPlayer owns NDSP channel 2, so the SFX pool lives on channels 3..6.
constexpr int SFX_CH_BASE = 3;
static constexpr int kSfxPoolSize = 4;
constexpr int SFX_CH_LAST = SFX_CH_BASE + kSfxPoolSize - 1;
constexpr size_t PCM_BUF_SAMPLES = 16384; // stereo sample frames per NDSP buffer
constexpr size_t PCM_BUF_BYTES   = PCM_BUF_SAMPLES * 4;
constexpr size_t SFX_SLOT_BYTES  = 256 * 1024; // 256 KB x 4 slots = 1 MB linear
constexpr size_t SFX_MAX_SAMPLES = SFX_SLOT_BYTES / 4; // worst-case stereo PCM16 frames

// Standard IMA-ADPCM step & index tables (4-bit IMA-ADPCM @ 24 kHz)
constexpr int8_t kIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

constexpr int16_t kStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

inline int16_t decodeImaNibble(uint8_t nibble, int32_t& pred, int32_t& idx) {
    int32_t step = kStepTable[idx];
    int32_t diff = step >> 3;
    if (nibble & 1) diff += step >> 2;
    if (nibble & 2) diff += step >> 1;
    if (nibble & 4) diff += step;
    if (nibble & 8) pred -= diff;
    else pred += diff;
    if (pred > 32767) pred = 32767;
    if (pred < -32768) pred = -32768;
    idx += kIndexTable[nibble & 0x0F];
    if (idx < 0) idx = 0;
    if (idx > 88) idx = 88;
    return static_cast<int16_t>(pred);
}

size_t decodeStereoImaBlock(const uint8_t* blk, size_t block_align, int16_t* out_pcm, size_t max_frames) {
    if (block_align < 8 || max_frames == 0) return 0;
    int32_t predL = static_cast<int16_t>(blk[0] | (blk[1] << 8));
    int32_t idxL  = std::min<int32_t>(88, blk[2]);
    int32_t predR = static_cast<int16_t>(blk[4] | (blk[5] << 8));
    int32_t idxR  = std::min<int32_t>(88, blk[6]);

    size_t frames = 0;
    out_pcm[frames * 2 + 0] = static_cast<int16_t>(predL);
    out_pcm[frames * 2 + 1] = static_cast<int16_t>(predR);
    frames++;

    size_t pos = 8;
    while (pos + 8 <= block_align && frames + 8 <= max_frames) {
        int16_t l8[8], r8[8];
        for (int i = 0; i < 4; ++i) {
            uint8_t b = blk[pos + i];
            l8[i * 2 + 0] = decodeImaNibble(b & 0x0F, predL, idxL);
            l8[i * 2 + 1] = decodeImaNibble((b >> 4) & 0x0F, predL, idxL);
        }
        pos += 4;
        for (int i = 0; i < 4; ++i) {
            uint8_t b = blk[pos + i];
            r8[i * 2 + 0] = decodeImaNibble(b & 0x0F, predR, idxR);
            r8[i * 2 + 1] = decodeImaNibble((b >> 4) & 0x0F, predR, idxR);
        }
        pos += 4;
        for (int i = 0; i < 8; ++i) {
            out_pcm[frames * 2 + 0] = l8[i];
            out_pcm[frames * 2 + 1] = r8[i];
            frames++;
        }
    }
    return frames;
}

struct WavInfo {
    uint16_t format_tag = 1;
    uint16_t channels = 2;
    uint32_t sample_rate = 24000;
    uint16_t block_align = 1024;
    uint32_t data_offset = 44;
    uint32_t data_size = 0;
};

struct StreamState {
    FILE* fp = nullptr;
    WavInfo wav;
    uint32_t cursor = 0;
    bool loop = true;
    bool playing = false;
    bool eof = false; // non-looping source exhausted; drain queued buffers first
    ndspWaveBuf bufs[2];
    uint8_t* linear_mem = nullptr;
    std::vector<uint8_t> block_scratch;
};

struct SfxSlot {
    int      ch = -1;
    ndspWaveBuf buf{};
    int16_t* linear_mem = nullptr;
    bool     playing = false;
    float    gain = 1.0f;          // fade multiplier applied on top of sound_vol_
    float    fade_target = 1.0f;
    float    fade_rate = 0.0f;    // gain units per second
    bool     stop_pending = false;
    uint32_t seq = 0;             // allocation order for FIFO preemption
};

StreamState g_bgm;
SfxSlot     g_sfx[kSfxPoolSize];
uint32_t    g_sfx_seq = 0;
u64 g_last_tick = 0;
const std::string g_empty_string;

void resetSfxSlot(SfxSlot& slot) {
    slot.playing = false;
    slot.gain = 1.0f;
    slot.fade_target = 1.0f;
    slot.fade_rate = 0.0f;
    slot.stop_pending = false;
}

void applySfxMix(int ch, float vol) {
    if (ch < 0) return;
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 1.0f) vol = 1.0f;
    float mix[12] = {0};
    mix[0] = vol;
    mix[1] = vol;
    ndspChnSetMix(ch, mix);
}

// Free slot first; when all four are busy, steal the oldest (FIFO/LRU).
SfxSlot* acquireSfxSlot() {
    for (SfxSlot& slot : g_sfx) {
        if (!slot.linear_mem) continue;
        if (!slot.playing) return &slot;
        if (slot.buf.status == NDSP_WBUF_DONE) {
            ndspChnWaveBufClear(slot.ch);
            resetSfxSlot(slot);
            return &slot;
        }
    }
    SfxSlot* oldest = nullptr;
    for (SfxSlot& slot : g_sfx) {
        if (!slot.linear_mem) continue;
        if (!oldest || slot.seq < oldest->seq) oldest = &slot;
    }
    if (!oldest) return nullptr;
    ndspChnWaveBufClear(oldest->ch);
    resetSfxSlot(*oldest);
    return oldest;
}

bool loadManifest(std::vector<std::string>& out, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    uint32_t count = 0;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "ZSTR", 4) != 0 ||
        fread(&count, 4, 1, f) != 1) {
        fclose(f);
        return false;
    }
    out.clear();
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

bool parseWav(FILE* f, WavInfo& st) {
    uint8_t riff[12];
    if (fread(riff, 1, 12, f) != 12) return false;
    if (memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) return false;

    bool got_fmt = false, got_data = false;
    while (!got_data) {
        uint8_t chdr[8];
        if (fread(chdr, 1, 8, f) != 8) break;
        uint32_t csize = 0;
        memcpy(&csize, chdr + 4, 4);
        if (memcmp(chdr, "fmt ", 4) == 0 && csize >= 16) {
            uint8_t fmt[16];
            if (fread(fmt, 1, 16, f) != 16) return false;
            memcpy(&st.format_tag, fmt + 0, 2);
            memcpy(&st.channels, fmt + 2, 2);
            memcpy(&st.sample_rate, fmt + 4, 4);
            memcpy(&st.block_align, fmt + 12, 2);
            if (csize > 16) fseek(f, csize - 16, SEEK_CUR);
            got_fmt = true;
        } else if (memcmp(chdr, "data", 4) == 0) {
            st.data_offset = static_cast<uint32_t>(ftell(f));
            st.data_size = csize;
            got_data = true;
        } else {
            fseek(f, csize + (csize & 1), SEEK_CUR);
        }
    }
    return got_fmt && got_data && st.sample_rate > 0 && (st.format_tag == 1 || st.format_tag == 0x0011);
}

bool fillBuffer(StreamState& st, int idx) {
    if (!st.fp || !st.playing || !st.linear_mem || st.wav.channels == 0) return false;
    int16_t* dst_pcm = reinterpret_cast<int16_t*>(st.linear_mem + idx * PCM_BUF_BYTES);
    size_t total_frames = 0;

    if (st.wav.format_tag == 0x0011 && st.wav.channels == 2 && st.wav.block_align >= 8) {
        if (st.block_scratch.size() < st.wav.block_align) st.block_scratch.resize(st.wav.block_align);
        while (total_frames + 1024 <= PCM_BUF_SAMPLES) {
            uint32_t rem = (st.cursor < st.wav.data_size) ? (st.wav.data_size - st.cursor) : 0;
            if (rem < st.wav.block_align) {
                if (st.loop && st.wav.data_size >= st.wav.block_align) {
                    st.cursor = 0;
                    fseek(st.fp, st.wav.data_offset, SEEK_SET);
                    rem = st.wav.data_size;
                } else {
                    break;
                }
            }
            size_t n = fread(st.block_scratch.data(), 1, st.wav.block_align, st.fp);
            if (n < st.wav.block_align) break;
            st.cursor += static_cast<uint32_t>(n);
            total_frames += decodeStereoImaBlock(
                st.block_scratch.data(), st.wav.block_align,
                dst_pcm + total_frames * 2, PCM_BUF_SAMPLES - total_frames);
        }
    } else {
        uint8_t* dst = reinterpret_cast<uint8_t*>(dst_pcm);
        size_t want = PCM_BUF_BYTES;
        size_t got = 0;
        while (got < want) {
            uint32_t rem = (st.cursor < st.wav.data_size) ? (st.wav.data_size - st.cursor) : 0;
            if (rem == 0) {
                if (st.loop && st.wav.data_size > 0) {
                    st.cursor = 0;
                    fseek(st.fp, st.wav.data_offset, SEEK_SET);
                    rem = st.wav.data_size;
                } else {
                    break;
                }
            }
            size_t chunk = (want - got < rem) ? (want - got) : rem;
            size_t n = fread(dst + got, 1, chunk, st.fp);
            if (n == 0) break;
            got += n;
            st.cursor += static_cast<uint32_t>(n);
        }
        total_frames = got / (st.wav.channels * 2);
    }

    if (total_frames == 0) {
        if (!st.loop) st.eof = true; // stop refilling; update() drains then finishes
        return false;
    }
    size_t out_bytes = total_frames * st.wav.channels * 2;
    memset(&st.bufs[idx], 0, sizeof(ndspWaveBuf));
    st.bufs[idx].data_vaddr = dst_pcm;
    st.bufs[idx].nsamples = static_cast<u32>(total_frames);
    st.bufs[idx].looping = false;
    DSP_FlushDataCache(dst_pcm, out_bytes);
    ndspChnWaveBufAdd(BGM_CH, &st.bufs[idx]);
    return true;
}

} // namespace

bool AudioEngine::init() {
    if (R_FAILED(ndspInit())) {
        return false;
    }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    // BGM=0, SFX=3..6; channel 2 is reserved by VideoPlayer.
    for (int ch = BGM_CH; ch <= SFX_CH_LAST; ++ch) {
        if (ch == 2) continue;
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        ndspChnSetFormat(ch, NDSP_FORMAT_STEREO_PCM16);
        ndspChnSetRate(ch, 24000.0f);
    }

    g_bgm.linear_mem = static_cast<uint8_t*>(linearAlloc(PCM_BUF_BYTES * 2));
    bool alloc_ok = (g_bgm.linear_mem != nullptr);
    for (int i = 0; i < kSfxPoolSize; ++i) {
        g_sfx[i].ch = SFX_CH_BASE + i;
        g_sfx[i].linear_mem = static_cast<int16_t*>(linearAlloc(SFX_SLOT_BYTES));
        if (!g_sfx[i].linear_mem) alloc_ok = false;
    }
    if (!alloc_ok) {
        // Stop NDSP before releasing DMA-visible linear memory.
        ndspExit();
        if (g_bgm.linear_mem) {
            linearFree(g_bgm.linear_mem);
            g_bgm.linear_mem = nullptr;
        }
        for (SfxSlot& slot : g_sfx) {
            if (slot.linear_mem) {
                linearFree(slot.linear_mem);
                slot.linear_mem = nullptr;
            }
        }
        return false;
    }
    // Optional fallback manifest; ScriptVM overrides via setManifest().
    loadManifest(manifest_, "romfs:/snd_manifest.zstr");
    g_last_tick = svcGetSystemTick();

    fade_target_  = 1.0f;
    fade_rate_    = 1000.0f;
    stop_pending_ = false;
    music_gain_   = 1.0f;
    initialized_ = true;
    applyMusicVolume();
    setSoundVolume(sound_vol_);
    return true;
}

void AudioEngine::setManifest(std::vector<std::string> manifest) {
    manifest_ = std::move(manifest);
}

const std::string& AudioEngine::trackName(uint32_t audio_id) const {
    if (audio_id >= manifest_.size()) return g_empty_string;
    return manifest_[audio_id];
}

void AudioEngine::applyMusicVolume() {
    if (!initialized_) return;
    float vol = music_vol_ * music_gain_;
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 1.0f) vol = 1.0f;
    float mix[12] = {0};
    mix[0] = vol;
    mix[1] = vol;
    ndspChnSetMix(BGM_CH, mix);
}

void AudioEngine::doStopMusic() {
    ndspChnWaveBufClear(BGM_CH);
    if (g_bgm.fp) {
        fclose(g_bgm.fp);
        g_bgm.fp = nullptr;
    }
    g_bgm.playing = false;
    g_bgm.eof = false;
    g_bgm.cursor = 0;
    current_bgm_  = 0xFFFFFFFF;
    stop_pending_ = false;
    fade_target_  = 1.0f;
    music_gain_   = 1.0f;
    applyMusicVolume();
}

void AudioEngine::shutdown() {
    if (!initialized_) return;

    // 1) Stop BGM and all SFX channels while NDSP is still alive.
    ndspChnWaveBufClear(BGM_CH);
    for (SfxSlot& slot : g_sfx) {
        ndspChnWaveBufClear(slot.ch);
        resetSfxSlot(slot);
    }
    g_bgm.playing = false;
    g_bgm.eof = false;
    g_bgm.cursor = 0;
    g_bgm.loop = true;
    current_bgm_  = 0xFFFFFFFF;
    stop_pending_ = false;
    fade_target_  = 1.0f;
    fade_rate_    = 1000.0f;
    music_gain_   = 1.0f;

    // 2) Tear down NDSP before freeing DMA-visible linear memory.
    ndspExit();

    // 3) Release linear buffers, then close the stream file handle.
    if (g_bgm.linear_mem) {
        linearFree(g_bgm.linear_mem);
        g_bgm.linear_mem = nullptr;
    }
    for (SfxSlot& slot : g_sfx) {
        if (slot.linear_mem) {
            linearFree(slot.linear_mem);
            slot.linear_mem = nullptr;
        }
    }
    if (g_bgm.fp) {
        fclose(g_bgm.fp);
        g_bgm.fp = nullptr;
    }
    initialized_ = false;
}

void AudioEngine::playMusic(uint32_t audio_id, uint32_t fade_ms, bool loop) {
    if (!initialized_ || audio_id >= manifest_.size()) return;
    if (audio_id == current_bgm_ && g_bgm.playing) return;

    // Hard-switch any previous track (fades do not cross between files).
    doStopMusic();
    memset(g_bgm.bufs, 0, sizeof(g_bgm.bufs));

    FILE* f = fopen(manifest_[audio_id].c_str(), "rb");
    if (!f) return;

    if (!parseWav(f, g_bgm.wav) || g_bgm.wav.channels == 0 || g_bgm.wav.channels > 2 ||
        (g_bgm.wav.format_tag == 0x0011 &&
         (g_bgm.wav.channels != 2 || g_bgm.wav.block_align < 8))) {
        fclose(f);
        return;
    }
    fseek(f, g_bgm.wav.data_offset, SEEK_SET);
    g_bgm.fp = f;
    g_bgm.cursor = 0;
    g_bgm.loop = loop;
    g_bgm.playing = true;
    current_bgm_ = audio_id;

    ndspChnSetRate(BGM_CH, static_cast<float>(g_bgm.wav.sample_rate));
    ndspChnSetFormat(BGM_CH, g_bgm.wav.channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);

    // Smooth fade-in from silence (fade_ms == 0 -> instant start).
    if (fade_ms > 0) {
        music_gain_  = 0.0f;
        fade_target_ = 1.0f;
        fade_rate_   = 1000.0f / static_cast<float>(fade_ms);
    } else {
        music_gain_  = 1.0f;
        fade_target_ = 1.0f;
        fade_rate_   = 1000.0f;
    }
    stop_pending_ = false;
    applyMusicVolume();

    g_bgm.eof = false;
    bool got0 = fillBuffer(g_bgm, 0);
    bool got1 = got0 && fillBuffer(g_bgm, 1);
    if (!got0 || !got1) g_bgm.eof = true; // empty/short source: finish cleanly
}

void AudioEngine::stopMusic(uint32_t fade_ms) {
    if (!initialized_ || !g_bgm.playing) return;
    if (fade_ms == 0) {
        doStopMusic();
        return;
    }
    // Smooth fade-out; update() finishes with doStopMusic() at zero gain.
    fade_target_  = 0.0f;
    fade_rate_    = 1000.0f / static_cast<float>(fade_ms);
    stop_pending_ = true;
}

void AudioEngine::playSound(uint32_t audio_id) {
    if (!initialized_ || audio_id >= manifest_.size()) return;

    FILE* f = fopen(manifest_[audio_id].c_str(), "rb");
    if (!f) return;

    WavInfo wi;
    if (!parseWav(f, wi) || wi.channels == 0 || wi.channels > 2) {
        fclose(f);
        return;
    }
    fseek(f, wi.data_offset, SEEK_SET);

    // Pick an idle voice, or preempt the oldest one; never silence newer SFX.
    SfxSlot* slot = acquireSfxSlot();
    if (!slot || !slot->linear_mem) {
        fclose(f);
        return;
    }

    size_t total_frames = 0;
    if (wi.format_tag == 0x0011) {
        if (wi.channels != 2 || wi.block_align < 8) {
            fclose(f);
            return;
        }
        std::vector<uint8_t> blk(wi.block_align);
        uint32_t consumed = 0;
        while (consumed + wi.block_align <= wi.data_size && total_frames + 1024 <= SFX_MAX_SAMPLES) {
            if (fread(blk.data(), 1, wi.block_align, f) < wi.block_align) break;
            consumed += wi.block_align;
            size_t frames = decodeStereoImaBlock(
                blk.data(), wi.block_align,
                slot->linear_mem + total_frames * 2, SFX_MAX_SAMPLES - total_frames);
            if (frames == 0) break;
            total_frames += frames;
        }
    } else {
        size_t to_read = std::min<size_t>(wi.data_size, SFX_SLOT_BYTES);
        size_t got = fread(slot->linear_mem, 1, to_read, f);
        total_frames = got / (static_cast<size_t>(wi.channels) * 2);
    }
    fclose(f);

    if (total_frames == 0) {
        resetSfxSlot(*slot);
        return;
    }

    ndspChnSetRate(slot->ch, static_cast<float>(wi.sample_rate));
    ndspChnSetFormat(slot->ch, wi.channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    resetSfxSlot(*slot);
    applySfxMix(slot->ch, sound_vol_ * slot->gain);

    memset(&slot->buf, 0, sizeof(ndspWaveBuf));
    slot->buf.data_vaddr = slot->linear_mem;
    slot->buf.nsamples = static_cast<u32>(total_frames);
    slot->buf.looping = false;
    DSP_FlushDataCache(slot->linear_mem, total_frames * wi.channels * 2);
    ndspChnWaveBufAdd(slot->ch, &slot->buf);
    slot->seq = ++g_sfx_seq;
    slot->playing = true;
}

void AudioEngine::stopSound(uint32_t fade_ms) {
    if (!initialized_) return;
    if (fade_ms == 0) {
        for (SfxSlot& slot : g_sfx) {
            ndspChnWaveBufClear(slot.ch);
            resetSfxSlot(slot);
        }
        return;
    }
    float rate = 1000.0f / static_cast<float>(fade_ms);
    for (SfxSlot& slot : g_sfx) {
        if (!slot.playing) continue;
        slot.fade_target = 0.0f;
        slot.fade_rate = rate;
        slot.stop_pending = true;
    }
}

void AudioEngine::setMusicVolume(float vol) {
    music_vol_ = std::clamp(vol, 0.0f, 1.0f);
    applyMusicVolume();
}

void AudioEngine::setSoundVolume(float vol) {
    sound_vol_ = std::clamp(vol, 0.0f, 1.0f);
    if (!initialized_) return;
    for (const SfxSlot& slot : g_sfx) {
        applySfxMix(slot.ch, sound_vol_ * slot.gain);
    }
}

void AudioEngine::update() {
    if (!initialized_ || suspended_) return;

    // Frame dt for fade ramping (update() takes no argument per the header).
    u64 now_tick = svcGetSystemTick();
    float dt = static_cast<float>(now_tick - g_last_tick) / static_cast<float>(SYSCLOCK_ARM11);
    g_last_tick = now_tick;
    if (dt <= 0.0f || dt > 0.25f) dt = 1.0f / 60.0f;

    // ---- SFX voice retirement / fade-out (all 4 pool channels) ----
    for (SfxSlot& slot : g_sfx) {
        if (!slot.playing) continue;
        if (slot.buf.status == NDSP_WBUF_DONE) {
            ndspChnWaveBufClear(slot.ch);
            resetSfxSlot(slot);
            applySfxMix(slot.ch, sound_vol_ * slot.gain);
            continue;
        }
        if (slot.fade_rate > 0.0f && slot.gain != slot.fade_target) {
            float step = slot.fade_rate * dt;
            if (slot.gain < slot.fade_target) slot.gain = std::min(slot.fade_target, slot.gain + step);
            else                              slot.gain = std::max(slot.fade_target, slot.gain - step);
            if (slot.stop_pending && slot.gain <= 0.0f) {
                ndspChnWaveBufClear(slot.ch);
                resetSfxSlot(slot);
            }
            applySfxMix(slot.ch, sound_vol_ * slot.gain);
        }
    }

    // ---- BGM fade in/out ----
    if (fade_rate_ > 0.0f && music_gain_ != fade_target_) {
        float step = fade_rate_ * dt;
        if (music_gain_ < fade_target_) music_gain_ = std::min(fade_target_, music_gain_ + step);
        else                             music_gain_ = std::max(fade_target_, music_gain_ - step);
        applyMusicVolume();
        if (stop_pending_ && music_gain_ <= 0.0f) {
            doStopMusic();
            return;
        }
    }

    // ---- BGM buffer refill ----
    if (!g_bgm.playing) return;
    int active = 0;
    for (int i = 0; i < 2; ++i) {
        if (!g_bgm.eof && g_bgm.bufs[i].status == NDSP_WBUF_DONE) {
            fillBuffer(g_bgm, i);
        }
        if (g_bgm.bufs[i].status == NDSP_WBUF_PLAYING || g_bgm.bufs[i].status == NDSP_WBUF_QUEUED) {
            active++;
        }
    }
    if (active == 0) {
        if (g_bgm.eof) {
            // EOF reached and every queued buffer is done: retire the voice.
            ndspChnWaveBufClear(BGM_CH);
            if (g_bgm.fp) {
                fclose(g_bgm.fp);
                g_bgm.fp = nullptr;
            }
            g_bgm.playing = false;
            g_bgm.eof = false;
            g_bgm.cursor = 0;
            g_bgm.loop = true;
            stop_pending_ = false;
            fade_target_  = 1.0f;
            fade_rate_    = 1000.0f;
            music_gain_   = 1.0f;
            applyMusicVolume();
            return;
        }
        // Unexpected gap: refill; a refill that hits EOF must not inflate underruns.
        fillBuffer(g_bgm, 0);
        fillBuffer(g_bgm, 1);
        if (!g_bgm.eof) underrun_count_++;
    }
}

void AudioEngine::onSuspend() {
    if (!initialized_ || suspended_) return;
    suspended_ = true;
    ndspChnSetPaused(BGM_CH, true);
    for (const SfxSlot& slot : g_sfx) {
        ndspChnSetPaused(slot.ch, true);
    }
}

void AudioEngine::onResume() {
    if (!initialized_ || !suspended_) return;
    suspended_ = false;
    g_last_tick = svcGetSystemTick();
    if (g_bgm.playing) ndspChnSetPaused(BGM_CH, false);
    for (const SfxSlot& slot : g_sfx) {
        if (slot.playing) ndspChnSetPaused(slot.ch, false);
    }
}

} // namespace zato
