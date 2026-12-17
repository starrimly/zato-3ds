#include "audio_engine.h"
#include <3ds.h>
#include <algorithm>
#include <cmath>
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
constexpr int BGM_BUFFERS = 6;
constexpr size_t PCM_BUF_SAMPLES = 4 * 1017;
constexpr size_t PCM_STRIDE = (PCM_BUF_SAMPLES * 4 + 31) & ~size_t(31);
constexpr size_t CSND_RING_HALF_SAMPLES = 16 * 1017;
static_assert(CSND_RING_HALF_SAMPLES * sizeof(int16_t) % 32 == 0);
constexpr size_t CSND_RING_SAMPLES      = CSND_RING_HALF_SAMPLES * 2;
constexpr size_t CSND_RING_BYTES        = CSND_RING_SAMPLES * sizeof(int16_t);
constexpr size_t SFX_SLOT_BYTES  = 256 * 1024; // 256 KB per slot
constexpr size_t SFX_MAX_SAMPLES = SFX_SLOT_BYTES / 4; // worst-case stereo PCM16 frames

// Standard IMA-ADPCM step & index tables (4-bit IMA-ADPCM @ 24 kHz)
constexpr int8_t kIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8,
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
    bool eof = false;
    int next_buffer = 0;
    ndspWaveBuf bufs[BGM_BUFFERS];
    uint8_t* linear_mem = nullptr;
    std::vector<uint8_t> block_scratch;
    std::vector<int16_t> interleave_scratch; // regular heap scratch for CSND deinterleaving
    // CSND ring-buffer streaming state
    u64 csnd_start_tick = 0;
    u64 csnd_suspend_tick = 0;
    u64 csnd_refilled = 0; // absolute count, including full ring revolutions
    u32 csnd_ticks_per_frame = 0;
    int csnd_drain_halves = 0;
};

struct SfxSlot {
    int      ch = -1;
    ndspWaveBuf buf{};
    int16_t* linear_mem = nullptr;
    int16_t* short_buffer = nullptr;
    bool     playing = false;
    float    gain = 1.0f;
    float    fade_target = 1.0f;
    float    fade_rate = 0.0f;
    bool     stop_pending = false;
    uint32_t seq = 0;
    u64      csnd_end_tick = 0;
};

StreamState g_bgm;
// The pump samples the playing window, never the future end of the decode queue.
// One ARM word keeps the 16-bit timestamp and Q15 amplitude coherent.
std::atomic<unsigned> meter_q15{0};
static unsigned meterClock() { return unsigned(svcGetSystemTick() >> 18) & 0xffffu; }
static void publishLevel(unsigned value) {
    meter_q15.store((meterClock()<<16) | std::min(value,32768u));
}
unsigned pcmRms(const int16_t* pcm, size_t count, const int16_t* right = nullptr) {
    if (!count) return 0;
    uint64_t sum = 0;
    for (size_t i = 0; i < count; ++i) {
        sum += pcm[i] * pcm[i];
        if (right) sum += right[i] * right[i];
    }
    return unsigned(std::sqrt(float(sum) / (right ? count * 2 : count)));
}
SfxSlot     g_sfx[kSfxPoolSize];
uint32_t    g_sfx_seq = 0;
u64 g_last_tick = 0;
const std::string g_empty_string;
LightLock     g_stream_lock{};
Thread        g_stream_thread = nullptr;
std::atomic<bool> g_stream_stop = false;
std::atomic<bool> g_bgm_stop_request = false;

struct StreamLockGuard {
    LightLock* lk;
    explicit StreamLockGuard(LightLock* l) : lk(l) { LightLock_Lock(lk); }
    ~StreamLockGuard() { LightLock_Unlock(lk); }
};

void resetSfxSlot(SfxSlot& slot) {
    if (slot.short_buffer) {
        linearFree(slot.linear_mem);
        slot.linear_mem = slot.short_buffer;
        slot.short_buffer = nullptr;
    }
    slot.playing = false;
    slot.gain = 1.0f;
    slot.fade_target = 1.0f;
    slot.fade_rate = 0.0f;
    slot.stop_pending = false;
    slot.csnd_end_tick = 0;
}

void applySfxMix(AudioBackendKind backend, int ch, float vol) {
    if (ch < 0) return;
    vol = std::clamp(vol, 0.0f, 1.0f);
    if (backend == AudioBackendKind::Ndsp) {
        float mix[12] = {0};
        mix[0] = vol;
        mix[1] = vol;
        AudioDeviceGuard device;
        ndspChnSetMix(ch, mix);
    } else if (backend == AudioBackendKind::Csnd) {
        AudioDeviceGuard device;
        CSND_SetVol(static_cast<u32>(ch), CSND_VOL(vol, 0.0f), 0);
        csndExecCmds(false);
    }
}

void stopSfxChannel(AudioBackendKind backend, int ch) {
    if (ch < 0) return;
    AudioDeviceGuard device;
    if (backend == AudioBackendKind::Ndsp) {
        ndspChnWaveBufClear(ch);
    } else if (backend == AudioBackendKind::Csnd) {
        CSND_SetPlayStateR(static_cast<u32>(ch), 0);
        csndExecCmds(true); // Wait before reusing or releasing a narration buffer.
    }
}

bool isSfxSlotDone(AudioBackendKind backend, const SfxSlot& slot) {
    if (!slot.playing) return true;
    AudioDeviceGuard device;
    if (backend == AudioBackendKind::Ndsp) {
        return slot.buf.status == NDSP_WBUF_DONE;
    }
    if (backend == AudioBackendKind::Csnd) {
        if (slot.csnd_end_tick != 0 && svcGetSystemTick() >= slot.csnd_end_tick) {
            return true;
        }
        u8 active = 0;
        if (R_SUCCEEDED(csndIsPlaying(static_cast<u32>(slot.ch), &active)) && active == 0) {
            return true;
        }
    }
    return false;
}

// Free slot first; when all allocated slots are busy, steal the oldest (FIFO/LRU).
SfxSlot* acquireSfxSlot(AudioBackendKind backend, bool steal) {
    for (SfxSlot& slot : g_sfx) {
        if (!slot.linear_mem || slot.ch < 0) continue;
        if (!slot.playing) return &slot;
        if (isSfxSlotDone(backend, slot)) {
            stopSfxChannel(backend, slot.ch);
            resetSfxSlot(slot);
            return &slot;
        }
    }
    if (!steal) return nullptr;
    SfxSlot* oldest = nullptr;
    for (SfxSlot& slot : g_sfx) {
        if (!slot.linear_mem || slot.ch < 0) continue;
        if (!oldest || slot.seq < oldest->seq) oldest = &slot;
    }
    if (!oldest) return nullptr;
    stopSfxChannel(backend, oldest->ch);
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

// Shared stream decoder: fills up to max_frames of interleaved PCM16 (1 or 2 channels).
size_t decodeStreamFrames(StreamState& st, int16_t* dst_pcm, size_t max_frames) {
    if (!st.fp || !st.playing || st.wav.channels == 0) return 0;
    size_t total_frames = 0;

    if (st.wav.format_tag == 0x0011 && st.wav.channels == 2 && st.wav.block_align >= 8) {
        if (st.block_scratch.size() < st.wav.block_align) st.block_scratch.resize(st.wav.block_align);
        while (total_frames + 1 + ((st.wav.block_align - 8) / 8) * 8 <= max_frames) {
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
                dst_pcm + total_frames * 2, max_frames - total_frames);
        }
    } else {
        uint8_t* dst = reinterpret_cast<uint8_t*>(dst_pcm);
        size_t want = max_frames * st.wav.channels * sizeof(int16_t);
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
        total_frames = got / (st.wav.channels * sizeof(int16_t));
    }
    return total_frames;
}

bool queueEmpty(const StreamState& st) {
    for (const auto& buf : st.bufs) {
        const auto status = buf.status;
        if (status == NDSP_WBUF_PLAYING || status == NDSP_WBUF_QUEUED) return false;
    }
    return true;
}

bool fillNdspBuffer(StreamState& st, int idx) {
    if (!st.fp || !st.playing || !st.linear_mem || st.wav.channels == 0) return false;
    int16_t* dst_pcm = reinterpret_cast<int16_t*>(st.linear_mem + idx * PCM_STRIDE);
    size_t total_frames = decodeStreamFrames(st, dst_pcm, PCM_BUF_SAMPLES);

    if (total_frames == 0) {
        if (!st.loop) st.eof = true;
        return false;
    }
    size_t out_bytes = total_frames * st.wav.channels * sizeof(int16_t);
    memset(&st.bufs[idx], 0, sizeof(ndspWaveBuf));
    st.bufs[idx].data_vaddr = dst_pcm;
    st.bufs[idx].nsamples = static_cast<u32>(total_frames);
    st.bufs[idx].looping = false;
    AudioDeviceGuard device;
    DSP_FlushDataCache(dst_pcm, out_bytes);
    ndspChnWaveBufAdd(BGM_CH, &st.bufs[idx]);
    return true;
}

// csndPlaySound programs a whole-number divider of the ARM11 clock / 4.
// 24 kHz becomes 24007.15 Hz. Nominal-rate scheduling loses a half-ring
// after ~38 minutes, even if every decode completes on time.
u32 csndTicksPerFrame(u32 rate) {
    return 4u * std::clamp<u32>(CSND_TIMER(rate), 0x42, 0xffff);
}

constexpr size_t CSND_CHUNK = 4 * 1017;
static_assert(CSND_RING_HALF_SAMPLES % CSND_CHUNK == 0);
constexpr size_t CSND_GUARD = 512; // let both stereo channels leave the span

size_t fillCsndSpan(StreamState& st, size_t offset, size_t frames, bool stereo_channels) {
    if (!st.linear_mem) return false;
    int16_t* ring_l = reinterpret_cast<int16_t*>(st.linear_mem);
    int16_t* ring_r = reinterpret_cast<int16_t*>(st.linear_mem + CSND_RING_BYTES);
    int16_t* dst_l = ring_l + offset;
    int16_t* dst_r = ring_r + offset;

    size_t total_frames = 0;
    if (!st.eof && st.fp && st.playing) {
        if (st.wav.channels == 2) {
            if (st.interleave_scratch.size() < frames * 2) {
                st.interleave_scratch.resize(frames * 2);
            }
            total_frames = decodeStreamFrames(st, st.interleave_scratch.data(), frames);
            if (stereo_channels) {
                for (size_t i = 0; i < total_frames; ++i) {
                    dst_l[i] = st.interleave_scratch[i * 2 + 0];
                    dst_r[i] = st.interleave_scratch[i * 2 + 1];
                }
            } else {
                for (size_t i = 0; i < total_frames; ++i) {
                    int32_t mix = (static_cast<int32_t>(st.interleave_scratch[i * 2 + 0]) +
                                   static_cast<int32_t>(st.interleave_scratch[i * 2 + 1])) >> 1;
                    dst_l[i] = static_cast<int16_t>(mix);
                }
            }
        } else {
            total_frames = decodeStreamFrames(st, dst_l, frames);
        }
        if (total_frames < frames && !st.loop) {
            st.eof = true;
        }
    }

    if (total_frames < frames) {
        size_t rem = frames - total_frames;
        memset(dst_l + total_frames, 0, rem * sizeof(int16_t));
        if (stereo_channels && st.wav.channels == 2) {
            memset(dst_r + total_frames, 0, rem * sizeof(int16_t));
        }
    }

    // Flush whole cache lines without changing neighbouring samples.
    const size_t begin = offset & ~size_t(15);
    const size_t bytes = (((offset + frames + 15) & ~size_t(15)) - begin) * sizeof(int16_t);
    AudioDeviceGuard device;
    CSND_FlushDataCache(ring_l + begin, bytes);
    if (stereo_channels && st.wav.channels == 2) {
        CSND_FlushDataCache(ring_r + begin, bytes);
    }
    return total_frames;
}

size_t fillCsndHalf(StreamState& st, int half, bool stereo) {
    return fillCsndSpan(st, half * CSND_RING_HALF_SAMPLES, CSND_RING_HALF_SAMPLES, stereo);
}

} // namespace

// Acquire after stream/video state locks. Never hold over file I/O or thread joins.
static LightLock g_device_lock;
AudioDeviceGuard::AudioDeviceGuard() { LightLock_Lock(&g_device_lock); }
AudioDeviceGuard::~AudioDeviceGuard() { LightLock_Unlock(&g_device_lock); }

const char* AudioEngine::backendName() const {
    switch (backend_) {
        case AudioBackendKind::Ndsp: return "NDSP";
        case AudioBackendKind::Csnd: return "CSND";
        default: return "NONE";
    }
}

bool AudioEngine::initNdsp() {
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

    g_bgm.linear_mem = static_cast<uint8_t*>(linearAlloc(PCM_STRIDE * BGM_BUFFERS));
    if (!g_bgm.linear_mem) {
        ndspExit();
        return false;
    }

    // Tiered linear heap allocation: preserve BGM even if SFX slots degrade (4 -> 2 -> 1 -> 0).
    sfx_slot_count_ = 0;
    for (int i = 0; i < kSfxPoolSize; ++i) {
        g_sfx[i].ch = SFX_CH_BASE + i;
        g_sfx[i].linear_mem = static_cast<int16_t*>(linearAlloc(SFX_SLOT_BYTES));
        if (!g_sfx[i].linear_mem) {
            g_sfx[i].ch = -1;
            break;
        }
        resetSfxSlot(g_sfx[i]);
        sfx_slot_count_++;
    }
    backend_ = AudioBackendKind::Ndsp;
    return true;
}

bool AudioEngine::initCsnd() {
    if (R_FAILED(csndInit())) {
        return false;
    }

    // Collect available hardware CSND channels from csndChannels bitmask (bits 8..31).
    int avail[32];
    int avail_count = 0;
    for (int ch = 8; ch < CSND_NUM_CHANNELS; ++ch) {
        if (csndChannels & BIT(ch)) {
            avail[avail_count++] = ch;
        }
    }
    if (avail_count < 1) {
        csndExit();
        return false;
    }

    int idx = 0;
    csnd_bgm_ch_l_ = avail[idx++];
    csnd_bgm_ch_r_ = (idx < avail_count) ? avail[idx++] : -1;
    csnd_vid_ch_l_ = (idx < avail_count) ? avail[idx++] : -1;
    csnd_vid_ch_r_ = (idx < avail_count) ? avail[idx++] : -1;

    g_bgm.linear_mem = static_cast<uint8_t*>(linearAlloc(CSND_RING_BYTES * 2));
    if (!g_bgm.linear_mem) {
        csndExit();
        csnd_bgm_ch_l_ = csnd_bgm_ch_r_ = csnd_vid_ch_l_ = csnd_vid_ch_r_ = -1;
        return false;
    }
    memset(g_bgm.linear_mem, 0, CSND_RING_BYTES * 2);

    sfx_slot_count_ = 0;
    for (int i = 0; i < kSfxPoolSize && idx < avail_count; ++i) {
        g_sfx[i].linear_mem = static_cast<int16_t*>(linearAlloc(SFX_SLOT_BYTES));
        if (!g_sfx[i].linear_mem) {
            g_sfx[i].ch = -1;
            break;
        }
        g_sfx[i].ch = avail[idx++];
        resetSfxSlot(g_sfx[i]);
        sfx_slot_count_++;
    }

    backend_ = AudioBackendKind::Csnd;
    return true;
}

void AudioEngine::bgmStreamThreadEntry(void* arg) {
    auto* eng = static_cast<AudioEngine*>(arg);
    while (!g_stream_stop) {
        eng->pumpBgm();
        svcSleepThread(10000000LL);
    }
}

bool AudioEngine::init() {
    if (initialized_) return true;

    LightLock_Init(&g_stream_lock);
    LightLock_Init(&g_device_lock);
    g_stream_stop = false;
    g_bgm_stop_request = false;

    for (SfxSlot& slot : g_sfx) {
        slot.ch = -1;
        slot.linear_mem = nullptr;
        resetSfxSlot(slot);
    }
    csnd_bgm_ch_l_ = csnd_bgm_ch_r_ = csnd_vid_ch_l_ = csnd_vid_ch_r_ = -1;
    backend_ = AudioBackendKind::None;
    sfx_slot_count_ = 0;

    if (!initNdsp()) {
        if (!initCsnd()) {
            backend_ = AudioBackendKind::None;
            return false;
        }
    }

    // Optional fallback manifest; ScriptVM overrides via setManifest().
    loadManifest(manifest_, "romfs:/snd_manifest.zstr");
    g_last_tick = svcGetSystemTick();

    fade_target_  = 1.0f;
    fade_rate_    = 1000.0f;
    stop_pending_ = false;
    music_gain_   = 1.0f;
    initialized_  = true;
    applyMusicVolume();
    setSoundVolume(sound_vol_);

    bool is_n3ds = false;
    APT_CheckNew3DS(&is_n3ds);
    s32 main_prio = 0x30;
    svcGetThreadPriority(&main_prio, CUR_THREAD_HANDLE);
    s32 stream_prio = std::min<s32>(0x3f, main_prio + 1);
    g_stream_thread = threadCreate(bgmStreamThreadEntry, this, 32 * 1024,
                                   stream_prio, is_n3ds ? 2 : 0, false);
    if (!g_stream_thread) {
        g_stream_thread = threadCreate(bgmStreamThreadEntry, this, 32 * 1024,
                                       stream_prio, -2, false);
    }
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
    float vol = std::clamp(music_vol_ * music_gain_, 0.0f, 1.0f);
    AudioDeviceGuard device;
    if (backend_ == AudioBackendKind::Ndsp) {
        float mix[12] = {0};
        mix[0] = vol;
        mix[1] = vol;
        ndspChnSetMix(BGM_CH, mix);
    } else if (backend_ == AudioBackendKind::Csnd && g_bgm.playing) {
        if (g_bgm.wav.channels == 2 && csnd_bgm_ch_r_ >= 0) {
            CSND_SetVol(static_cast<u32>(csnd_bgm_ch_l_), CSND_VOL(vol, -1.0f), 0);
            CSND_SetVol(static_cast<u32>(csnd_bgm_ch_r_), CSND_VOL(vol, +1.0f), 0);
        } else if (csnd_bgm_ch_l_ >= 0) {
            CSND_SetVol(static_cast<u32>(csnd_bgm_ch_l_), CSND_VOL(vol, 0.0f), 0);
        }
        csndExecCmds(false);
    }
}

void AudioEngine::doStopMusicLocked() {
    {
        AudioDeviceGuard device;
        if (backend_ == AudioBackendKind::Ndsp) {
            ndspChnWaveBufClear(BGM_CH);
        } else if (backend_ == AudioBackendKind::Csnd) {
            if (csnd_bgm_ch_l_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_bgm_ch_l_), 0);
            if (csnd_bgm_ch_r_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_bgm_ch_r_), 0);
            csndExecCmds(true);
        }
    }
    if (g_bgm.fp) {
        fclose(g_bgm.fp);
        g_bgm.fp = nullptr;
    }
    meter_q15 = 0;
    g_bgm.playing = false;
    g_bgm.eof = false;
    g_bgm.cursor = 0;
    g_bgm.csnd_drain_halves = 0;
    g_bgm_stop_request = false;
    current_bgm_  = 0xFFFFFFFF;
    stop_pending_ = false;
    fade_target_  = 1.0f;
    music_gain_   = 1.0f;
    applyMusicVolume();
}

void AudioEngine::doStopMusic() {
    StreamLockGuard guard(&g_stream_lock);
    doStopMusicLocked();
}

void AudioEngine::shutdown() {
    if (!initialized_) return;

    // 0) Stop the background BGM streaming thread before touching DSP/CSND.
    if (g_stream_thread) {
        g_stream_stop = true;
        threadJoin(g_stream_thread, U64_MAX);
        threadFree(g_stream_thread);
        g_stream_thread = nullptr;
    }
    g_bgm_stop_request = false;

    // 1) Stop BGM and all SFX channels while backend is still alive.
    if (backend_ == AudioBackendKind::Ndsp) {
        ndspChnWaveBufClear(BGM_CH);
        for (SfxSlot& slot : g_sfx) {
            if (slot.ch >= 0) ndspChnWaveBufClear(slot.ch);
            resetSfxSlot(slot);
        }
    } else if (backend_ == AudioBackendKind::Csnd) {
        if (csnd_bgm_ch_l_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_bgm_ch_l_), 0);
        if (csnd_bgm_ch_r_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_bgm_ch_r_), 0);
        for (SfxSlot& slot : g_sfx) {
            if (slot.ch >= 0) CSND_SetPlayStateR(static_cast<u32>(slot.ch), 0);
        }
        csndExecCmds(true);
        for (SfxSlot& slot : g_sfx) resetSfxSlot(slot);
    }

    meter_q15 = 0;
    g_bgm.playing = false;
    g_bgm.eof = false;
    g_bgm.cursor = 0;
    g_bgm.loop = true;
    current_bgm_  = 0xFFFFFFFF;
    stop_pending_ = false;
    fade_target_  = 1.0f;
    fade_rate_    = 1000.0f;
    music_gain_   = 1.0f;

    // 2) Tear down backend before freeing DMA-visible linear memory.
    if (backend_ == AudioBackendKind::Ndsp) {
        ndspExit();
    } else if (backend_ == AudioBackendKind::Csnd) {
        csndExit();
    }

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
        slot.ch = -1;
    }
    if (g_bgm.fp) {
        fclose(g_bgm.fp);
        g_bgm.fp = nullptr;
    }
    g_bgm.interleave_scratch.clear();
    csnd_bgm_ch_l_ = csnd_bgm_ch_r_ = csnd_vid_ch_l_ = csnd_vid_ch_r_ = -1;
    sfx_slot_count_ = 0;
    backend_ = AudioBackendKind::None;
    initialized_ = false;
}

bool AudioEngine::playMusic(uint32_t audio_id, uint32_t fade_ms, bool loop) {
    if (!initialized_ || audio_id >= manifest_.size()) return false;
    StreamLockGuard guard(&g_stream_lock);
    if (audio_id == current_bgm_ && g_bgm.playing) return true;

    // Hard-switch any previous track (fades do not cross between files).
    doStopMusicLocked();
    memset(g_bgm.bufs, 0, sizeof(g_bgm.bufs));

    FILE* f = fopen(manifest_[audio_id].c_str(), "rb");
    if (!f) return false;

    // Amortize RomFS calls across multiple 1 KiB ADPCM blocks.
    setvbuf(f, nullptr, _IOFBF, 16 * 1024);
    if (!parseWav(f, g_bgm.wav) || g_bgm.wav.channels == 0 || g_bgm.wav.channels > 2 ||
        (g_bgm.wav.format_tag == 0x0011 &&
         (g_bgm.wav.channels != 2 || g_bgm.wav.block_align < 8))) {
        fclose(f);
        return false;
    }
    fseek(f, g_bgm.wav.data_offset, SEEK_SET);
    g_bgm.fp = f;
    g_bgm.next_buffer = 0;
    g_bgm.cursor = 0;
    g_bgm.loop = loop;
    g_bgm.playing = true;
    g_bgm.eof = false;
    g_bgm_stop_request = false;
    current_bgm_ = audio_id;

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

    if (backend_ == AudioBackendKind::Ndsp) {
        {
            AudioDeviceGuard device;
            ndspChnSetRate(BGM_CH, static_cast<float>(g_bgm.wav.sample_rate));
            ndspChnSetFormat(BGM_CH, g_bgm.wav.channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
        }
        applyMusicVolume();

        if (!fillNdspBuffer(g_bgm, 0)) {
            doStopMusicLocked();
            return false;
        }
        for (int i = 1; i < BGM_BUFFERS; ++i) {
            if (!fillNdspBuffer(g_bgm, i)) break;
        }
        return true;
    }

    if (backend_ == AudioBackendKind::Csnd) {
        bool stereo_ch = (g_bgm.wav.channels == 2 && csnd_bgm_ch_r_ >= 0);
        if (!fillCsndHalf(g_bgm, 0, stereo_ch)) {
            doStopMusicLocked();
            return false;
        }
        fillCsndHalf(g_bgm, 1, stereo_ch);

        float vol = std::clamp(music_vol_ * music_gain_, 0.0f, 1.0f);
        uint8_t* ring_l = g_bgm.linear_mem;
        uint8_t* ring_r = g_bgm.linear_mem + CSND_RING_BYTES;
        AudioDeviceGuard device;
        u32 flags = SOUND_REPEAT | SOUND_FORMAT_16BIT | SOUND_LINEAR_INTERP;
        if (stereo_ch) {
            csndPlaySound(csnd_bgm_ch_l_, flags, g_bgm.wav.sample_rate, vol, -1.0f,
                          ring_l, ring_l, static_cast<u32>(CSND_RING_BYTES));
            csndPlaySound(csnd_bgm_ch_r_, flags, g_bgm.wav.sample_rate, vol, +1.0f,
                          ring_r, ring_r, static_cast<u32>(CSND_RING_BYTES));
        } else {
            csndPlaySound(csnd_bgm_ch_l_, flags, g_bgm.wav.sample_rate, vol, 0.0f,
                          ring_l, ring_l, static_cast<u32>(CSND_RING_BYTES));
        }
        g_bgm.csnd_start_tick = svcGetSystemTick();
        g_bgm.csnd_refilled = 0;
        g_bgm.csnd_ticks_per_frame = csndTicksPerFrame(g_bgm.wav.sample_rate);
        g_bgm.csnd_drain_halves = 0;
        return true;
    }

    doStopMusicLocked();
    return false;
}

void AudioEngine::stopMusic(uint32_t fade_ms) {
    if (!initialized_) return;
    StreamLockGuard guard(&g_stream_lock);
    if (!g_bgm.playing) return;
    if (fade_ms == 0) {
        doStopMusicLocked();
        return;
    }
    fade_target_  = 0.0f;
    fade_rate_    = 1000.0f / static_cast<float>(fade_ms);
    stop_pending_ = true;
}

void AudioEngine::playSound(uint32_t audio_id, float gain) {
    if (!initialized_ || audio_id >= manifest_.size() || sfx_slot_count_ <= 0) return;

    const bool ui = gain < 1.f;
    SfxSlot* slot = acquireSfxSlot(backend_, !ui);
    if (!slot || !slot->linear_mem || slot->ch < 0) return;
    struct Clip { uint32_t id = kNoTex; WavInfo wav{}; std::vector<int16_t> pcm; };
    static Clip clips[3]; // button, pop and kb. Cache before CSND mono conversion.
    Clip* clip = nullptr;
    if (ui) for (auto& c : clips) {
        if (c.id == audio_id || c.id == kNoTex) { clip = &c; break; }
    }
    WavInfo wi;
    int16_t* narration = nullptr;
    size_t total_frames = 0;
    if (clip && clip->id == audio_id) {
        wi = clip->wav;
        total_frames = clip->pcm.size() / wi.channels;
        memcpy(slot->linear_mem, clip->pcm.data(), clip->pcm.size()*sizeof(int16_t));
    } else {
        FILE* f = fopen(manifest_[audio_id].c_str(), "rb");
        if (!f) return;
        if (!parseWav(f, wi) || wi.channels == 0 || wi.channels > 2) {
            fclose(f);
            return;
        }
        fseek(f, wi.data_offset, SEEK_SET);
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
            if (manifest_[audio_id].find("/voice_poem") != std::string::npos &&
                wi.channels == 1 && wi.data_size <= 1024*1024) {
                narration = static_cast<int16_t*>(linearAlloc(wi.data_size));
                if (!narration) { fclose(f); return; }
                to_read = wi.data_size;
            }
            size_t got = fread(narration ? narration : slot->linear_mem, 1, to_read, f);
            total_frames = got / (static_cast<size_t>(wi.channels) * sizeof(int16_t));
        }
        fclose(f);

        if (total_frames == 0) {
            if (narration) linearFree(narration);
            resetSfxSlot(*slot);
            return;
        }

        if (clip && !narration) {
            clip->id = audio_id;
            clip->wav = wi;
            clip->pcm.assign(slot->linear_mem, slot->linear_mem + total_frames*wi.channels);
        }
    }
    resetSfxSlot(*slot);
    if (narration) {
        slot->short_buffer = slot->linear_mem;
        slot->linear_mem = narration;
    }
    slot->gain = std::clamp(gain, 0.f, 1.f);
    if (backend_ == AudioBackendKind::Ndsp) {
        {
            AudioDeviceGuard device;
            ndspChnSetRate(slot->ch, static_cast<float>(wi.sample_rate));
            ndspChnSetFormat(slot->ch, wi.channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
        }
        applySfxMix(backend_, slot->ch, sound_vol_ * slot->gain);

        memset(&slot->buf, 0, sizeof(ndspWaveBuf));
        slot->buf.data_vaddr = slot->linear_mem;
        slot->buf.nsamples = static_cast<u32>(total_frames);
        slot->buf.looping = false;
        AudioDeviceGuard device;
        DSP_FlushDataCache(slot->linear_mem, total_frames * wi.channels * sizeof(int16_t));
        ndspChnWaveBufAdd(slot->ch, &slot->buf);
    } else if (backend_ == AudioBackendKind::Csnd) {
        // Downmix stereo SFX in-place to mono PCM16 so each SFX uses 1 CSND channel.
        if (wi.channels == 2) {
            for (size_t i = 0; i < total_frames; ++i) {
                int32_t mix = (static_cast<int32_t>(slot->linear_mem[i * 2 + 0]) +
                               static_cast<int32_t>(slot->linear_mem[i * 2 + 1])) >> 1;
                slot->linear_mem[i] = static_cast<int16_t>(mix);
            }
        }
        size_t bytes = total_frames * sizeof(int16_t);
        AudioDeviceGuard device;
        CSND_FlushDataCache(slot->linear_mem, static_cast<u32>(bytes));
        float vol = std::clamp(sound_vol_ * slot->gain, 0.0f, 1.0f);
        csndPlaySound(slot->ch, SOUND_ONE_SHOT | SOUND_FORMAT_16BIT | SOUND_LINEAR_INTERP,
                      wi.sample_rate, vol, 0.0f,
                      slot->linear_mem, slot->linear_mem, static_cast<u32>(bytes));
        u64 dur_ticks = (static_cast<u64>(total_frames) * SYSCLOCK_ARM11) / wi.sample_rate;
        slot->csnd_end_tick = svcGetSystemTick() + dur_ticks + (SYSCLOCK_ARM11 / 20);
    }

    slot->seq = ++g_sfx_seq;
    slot->playing = true;
}

void AudioEngine::stopSound(uint32_t fade_ms) {
    if (!initialized_) return;
    if (fade_ms == 0) {
        for (SfxSlot& slot : g_sfx) {
            if (slot.ch >= 0) stopSfxChannel(backend_, slot.ch);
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
        if (slot.ch >= 0 && (backend_ == AudioBackendKind::Ndsp || slot.playing)) {
            applySfxMix(backend_, slot.ch, sound_vol_ * slot.gain);
        }
    }
}

float AudioEngine::musicLevel() const {
    unsigned packet=meter_q15.load();
    if (((meterClock()-(packet>>16)) & 0xffffu)>64) return 0.f;
    return (packet & 0xffffu) * music_vol_ * music_gain_ / 32768.f;
}
bool AudioEngine::streamThreadActive() const { return g_stream_thread != nullptr; }
bool AudioEngine::musicFileOpen() const {
    StreamLockGuard guard(&g_stream_lock);
    return g_bgm.fp != nullptr;
}

void AudioEngine::pumpBgm() {
    StreamLockGuard guard(&g_stream_lock);
    if (!initialized_ || suspended_ || !g_bgm.playing || g_bgm_stop_request) return;

    if (backend_ == AudioBackendKind::Ndsp) {
        unsigned level = 0;
        for (const auto& buf : g_bgm.bufs) {
            if (buf.status != NDSP_WBUF_PLAYING) continue;
            const size_t pos = ndspChnGetSamplePos(BGM_CH);
            if (pos < buf.nsamples && buf.status == NDSP_WBUF_PLAYING) {
                const auto* pcm = static_cast<const int16_t*>(buf.data_vaddr);
                const size_t channels = g_bgm.wav.channels;
                level = pcmRms(pcm + pos * channels, std::min<size_t>(512, buf.nsamples-pos)*channels);
            }
            break;
        }
        publishLevel(level);
        // Sample before resubmitting. A successful refill would hide an empty queue.
        const bool drained = queueEmpty(g_bgm);
        if (drained && g_bgm.eof) {
            g_bgm_stop_request = true;
            return;
        }
        if (drained && g_bgm.loop) ++underrun_count_;
        for (int i = 0; i < BGM_BUFFERS && !g_bgm.eof; ++i) {
            // A delayed pump may cross the ring boundary. Refill in playback order.
            const int slot = g_bgm.next_buffer;
            if (!drained && g_bgm.bufs[slot].status != NDSP_WBUF_DONE) break;
            if (!fillNdspBuffer(g_bgm, slot)) break;
            g_bgm.next_buffer = (slot + 1) % BGM_BUFFERS;
        }
    } else if (backend_ == AudioBackendKind::Csnd) {
        u64 now_tick = svcGetSystemTick();
        u64 elapsed_ticks = (now_tick >= g_bgm.csnd_start_tick) ? (now_tick - g_bgm.csnd_start_tick) : 0;
        u64 played_samples = elapsed_ticks / g_bgm.csnd_ticks_per_frame;
        const size_t pos = played_samples % CSND_RING_SAMPLES;
        auto* pcm = reinterpret_cast<const int16_t*>(g_bgm.linear_mem) + pos;
        publishLevel(pcmRms(pcm, std::min<size_t>(512, CSND_RING_SAMPLES-pos),
                           g_bgm.wav.channels == 2 && csnd_bgm_ch_r_ >= 0 ? pcm + CSND_RING_SAMPLES : nullptr));
        // Spread the work across eight spans instead of decoding a whole
        // half in a burst. Preserve half-based draining for non-looping audio.
        const size_t span = g_bgm.loop ? CSND_CHUNK : CSND_RING_HALF_SAMPLES;
        const u64 slots = CSND_RING_SAMPLES / span;
        const u64 due = played_samples > CSND_GUARD ? (played_samples - CSND_GUARD) / span : 0;
        if (due <= g_bgm.csnd_refilled) return;
        // Reserve decode and cache flush time before DMA reaches the next span.
        const u64 current = (played_samples + CSND_GUARD) / span;
        if (current - g_bgm.csnd_refilled >= slots) {
            // Never overwrite the active span after a long scheduling stall.
            const u64 missed = current - g_bgm.csnd_refilled - slots + 1;
            underrun_count_ += static_cast<u32>(missed);
            g_bgm.csnd_refilled += missed;
        }
        // One span per wakeup. Re-read the playhead before any catch-up work.
        if (g_bgm.csnd_refilled >= due) return;
        const size_t offset = (g_bgm.csnd_refilled % slots) * span;
        const bool stereo = g_bgm.wav.channels == 2 && csnd_bgm_ch_r_ >= 0;
        const bool draining = g_bgm.eof;
        const size_t written = fillCsndSpan(g_bgm, offset, span, stereo);
        ++g_bgm.csnd_refilled;
        if (g_bgm.loop && written != span) ++underrun_count_;
        if (draining && ++g_bgm.csnd_drain_halves >= 2) g_bgm_stop_request = true;
    }
}

void AudioEngine::update() {
    if (!initialized_ || suspended_) return;

    u64 now_tick = svcGetSystemTick();
    float dt = static_cast<float>(now_tick - g_last_tick) / static_cast<float>(SYSCLOCK_ARM11);
    g_last_tick = now_tick;
    if (dt <= 0.0f || dt > 0.25f) dt = 1.0f / 60.0f;

    // ---- SFX voice retirement / fade-out ----
    for (SfxSlot& slot : g_sfx) {
        if (!slot.playing || slot.ch < 0) continue;
        if (isSfxSlotDone(backend_, slot)) {
            stopSfxChannel(backend_, slot.ch);
            resetSfxSlot(slot);
            if (backend_ == AudioBackendKind::Ndsp) {
                applySfxMix(backend_, slot.ch, sound_vol_ * slot.gain);
            }
            continue;
        }
        if (slot.fade_rate > 0.0f && slot.gain != slot.fade_target) {
            float step = slot.fade_rate * dt;
            if (slot.gain < slot.fade_target) slot.gain = std::min(slot.fade_target, slot.gain + step);
            else                              slot.gain = std::max(slot.fade_target, slot.gain - step);
            if (slot.stop_pending && slot.gain <= 0.0f) {
                stopSfxChannel(backend_, slot.ch);
                resetSfxSlot(slot);
            } else {
                applySfxMix(backend_, slot.ch, sound_vol_ * slot.gain);
            }
        }
    }

    // ---- BGM EOF drain stop request from streaming thread ----
    if (g_bgm_stop_request) {
        doStopMusic();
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

    // ---- Single-thread fallback if background stream thread failed to start ----
    if (!g_stream_thread) {
        pumpBgm();
        if (g_bgm_stop_request) {
            doStopMusic();
        }
    }
}

void AudioEngine::onSuspend() {
    if (!initialized_) return;
    StreamLockGuard guard(&g_stream_lock);
    if (suspended_) return;
    suspended_ = true;
    meter_q15 = 0;
    AudioDeviceGuard device;
    if (backend_ == AudioBackendKind::Ndsp) {
        ndspChnSetPaused(BGM_CH, true);
        for (const SfxSlot& slot : g_sfx) {
            if (slot.ch >= 0) ndspChnSetPaused(slot.ch, true);
        }
    } else if (backend_ == AudioBackendKind::Csnd) {
        g_bgm.csnd_suspend_tick = svcGetSystemTick();
        if (g_bgm.playing) {
            if (csnd_bgm_ch_l_ >= 0) CSND_SetPlayState(static_cast<u32>(csnd_bgm_ch_l_), 0);
            if (csnd_bgm_ch_r_ >= 0) CSND_SetPlayState(static_cast<u32>(csnd_bgm_ch_r_), 0);
        }
        for (const SfxSlot& slot : g_sfx) {
            if (slot.playing && slot.ch >= 0) CSND_SetPlayState(static_cast<u32>(slot.ch), 0);
        }
        csndExecCmds(true);
    }
}

void AudioEngine::onResume() {
    if (!initialized_) return;
    StreamLockGuard guard(&g_stream_lock);
    if (!suspended_) return;
    suspended_ = false;
    u64 now = svcGetSystemTick();
    g_last_tick = now;
    AudioDeviceGuard device;
    if (backend_ == AudioBackendKind::Ndsp) {
        if (g_bgm.playing) ndspChnSetPaused(BGM_CH, false);
        for (const SfxSlot& slot : g_sfx) {
            if (slot.playing && slot.ch >= 0) ndspChnSetPaused(slot.ch, false);
        }
    } else if (backend_ == AudioBackendKind::Csnd) {
        if (now > g_bgm.csnd_suspend_tick) {
            u64 delta = now - g_bgm.csnd_suspend_tick;
            g_bgm.csnd_start_tick += delta;
            for (SfxSlot& slot : g_sfx) {
                if (slot.playing && slot.csnd_end_tick != 0) slot.csnd_end_tick += delta;
            }
        }
        if (g_bgm.playing) {
            if (csnd_bgm_ch_l_ >= 0) CSND_SetPlayState(static_cast<u32>(csnd_bgm_ch_l_), 1);
            if (g_bgm.wav.channels == 2 && csnd_bgm_ch_r_ >= 0) {
                CSND_SetPlayState(static_cast<u32>(csnd_bgm_ch_r_), 1);
            }
        }
        for (const SfxSlot& slot : g_sfx) {
            if (slot.playing && slot.ch >= 0) CSND_SetPlayState(static_cast<u32>(slot.ch), 1);
        }
        csndExecCmds(true);
    }
}

} // namespace zato
