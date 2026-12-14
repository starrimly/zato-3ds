#include "video_player.h"
#include "util.h"
#include <algorithm>
#include <csetjmp>
#include <cstring>
#include <jpeglib.h>

namespace zato {

namespace {

constexpr int VIDEO_CH = 2; // BGM=0 / SFX=3..6 are owned by AudioEngine
constexpr int VID_NDSP_BUFS = 4;
constexpr size_t VID_NDSP_FRAMES = 4096; // ~170.7ms @ 24kHz per NDSP buffer (4x = ~682.7ms total)
constexpr size_t VID_BUF_SAMPLES = 16 * 1017; // stereo sample frames per CSND half-ring
constexpr size_t VID_BUF_BYTES   = VID_BUF_SAMPLES * 4;
constexpr size_t VID_CSND_RING_SAMPLES = VID_BUF_SAMPLES * 2;
constexpr size_t VID_CSND_RING_BYTES   = VID_CSND_RING_SAMPLES * sizeof(int16_t);
// Video texture dimensions are dynamically chosen per hardware tier:
// Full (New 3DS): 512x256; Compact (Old 3DS, 1/2 IDCT): 256x128.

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

bool parseWav(FILE* f, uint16_t& format_tag, uint16_t& channels, uint32_t& sample_rate,
              uint16_t& block_align, uint32_t& data_offset, uint32_t& data_size) {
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
            memcpy(&format_tag, fmt + 0, 2);
            memcpy(&channels, fmt + 2, 2);
            memcpy(&sample_rate, fmt + 4, 4);
            memcpy(&block_align, fmt + 12, 2);
            if (csize > 16) fseek(f, csize - 16, SEEK_CUR);
            got_fmt = true;
        } else if (memcmp(chdr, "data", 4) == 0) {
            data_offset = static_cast<uint32_t>(ftell(f));
            data_size = csize;
            got_data = true;
        } else {
            fseek(f, csize + (csize & 1), SEEK_CUR);
        }
    }
    return got_fmt && got_data && sample_rate > 0 &&
           (format_tag == 1 || format_tag == 0x0011);
}

// libjpeg setjmp error manager: one corrupt frame must never crash the app.
struct JpegErrorMgr {
    jpeg_error_mgr pub;
    jmp_buf jmp;
};

void jpegErrorExit(j_common_ptr cinfo) {
    JpegErrorMgr* err = reinterpret_cast<JpegErrorMgr*>(cinfo->err);
    longjmp(err->jmp, 1);
}

} // namespace

VideoPlayer::~VideoPlayer() {
    close();
}

bool VideoPlayer::open(const char* zvid_path, const char* wav_path, AudioEngine* audio, bool half_idct) {
    close();
    half_idct_ = half_idct;
    tex_w_ = half_idct_ ? 256 : 512;
    tex_h_ = half_idct_ ? 128 : 256;

    // ---- ZVID header + index ----
    vid_fp_ = fopen(zvid_path, "rb");
    if (!vid_fp_) return false;

    uint8_t hdr[24];
    if (fread(hdr, 1, 24, vid_fp_) != 24 || memcmp(hdr, "ZVID", 4) != 0) {
        fclose(vid_fp_); vid_fp_ = nullptr;
        return false;
    }
    uint16_t version = 0;
    memcpy(&version, hdr + 4, 2);
    memcpy(&width_, hdr + 6, 2);
    memcpy(&height_, hdr + 8, 2);
    memcpy(&fps_, hdr + 10, 2);
    uint32_t reserved = 0;
    memcpy(&frame_count_, hdr + 16, 4);
    memcpy(&duration_ms_, hdr + 20, 4);
    (void)reserved;
    if (version != 1 || frame_count_ == 0 || fps_ == 0 || width_ == 0 || height_ == 0) {
        fclose(vid_fp_); vid_fp_ = nullptr;
        return false;
    }

    frame_off_.resize(frame_count_);
    frame_sz_.resize(frame_count_);
    for (uint32_t i = 0; i < frame_count_; ++i) {
        uint8_t ent[8];
        if (fread(ent, 1, 8, vid_fp_) != 8) {
            fclose(vid_fp_); vid_fp_ = nullptr; frame_off_.clear(); frame_sz_.clear();
            return false;
        }
        memcpy(&frame_off_[i], ent + 0, 4);
        memcpy(&frame_sz_[i], ent + 4, 4);
    }

    dec_w_ = half_idct_ ? std::max<uint16_t>(1, width_ / 2) : width_;
    dec_h_ = half_idct_ ? std::max<uint16_t>(1, height_ / 2) : height_;
    if (dec_w_ > tex_w_ || dec_h_ > tex_h_) {
        tex_w_ = 512;
        tex_h_ = 256;
    }

    // ---- GPU resources (verified PICA200 RGB565 constants) ----
    if (!C3D_TexInit(&tex_, tex_w_, tex_h_, GPU_RGB565)) {
        fclose(vid_fp_); vid_fp_ = nullptr; frame_off_.clear(); frame_sz_.clear();
        return false;
    }
    tex_init_ = true;
    C3D_TexSetFilter(&tex_, half_idct_ ? GPU_LINEAR : GPU_NEAREST,
                     half_idct_ ? GPU_LINEAR : GPU_NEAREST);

    const size_t buf_bytes = static_cast<size_t>(tex_w_) * tex_h_ * sizeof(uint16_t);
    for (int i = 0; i < kSlots; ++i) {
        linear_buf_[i] = static_cast<uint16_t*>(linearAlloc(buf_bytes));
        if (!linear_buf_[i]) {
            close();
            return false;
        }
        memset(linear_buf_[i], 0, buf_bytes);
        slots_[i].frame = 0xFFFFFFFFu;
        slots_[i].ready = false;
    }
    pinned_slot_ = -1;
    requested_frame_ = 0;
    uploaded_frame_ = 0xFFFFFFFFu;
    thread_stop_ = false;
    thread_started_ = false;
    cpu_limit_raised_ = false;
    decode_core_ = -1;
    frames_shown_ = 0;
    frames_late_ = 0;
    max_dec_ticks_ = 0;
    LightLock_Init(&lock_);
    LightLock_Init(&audio_lock_);
    LightEvent_Init(&req_event_, RESET_ONESHOT);

    subtex_ = { dec_w_, dec_h_, 0.0f, 1.0f,
                static_cast<float>(dec_w_) / static_cast<float>(tex_w_),
                1.0f - (static_cast<float>(dec_h_) / static_cast<float>(tex_h_)) };
    img_ = { &tex_, &subtex_ };

    row_buf_.resize(static_cast<size_t>(dec_w_) * 3 + 16);
    frame_buf_.reserve(64 * 1024);

    // ---- companion audio (NDSP ch2 or CSND fallback; silent if backend==None) ----
    audio_ = audio;
    audio_backend_ = audio ? audio->backendKind() : AudioBackendKind::None;
    memset(abufs_, 0, sizeof(abufs_));
    memset(abuf_start_, 0, sizeof(abuf_start_));
    queued_samples_ = 0;
    elapsed_ms_ = 0;
    last_clock_samples_ = 0;
    eos_tick_ = 0;
    eos_seen_ = false;

    if (wav_path && audio_backend_ != AudioBackendKind::None) {
        wav_fp_ = fopen(wav_path, "rb");
        if (wav_fp_ && parseWav(wav_fp_, wav_format_, wav_channels_, wav_rate_,
                                wav_block_align_, wav_data_offset_, wav_data_size_)) {
            fseek(wav_fp_, wav_data_offset_, SEEK_SET);
            const size_t audio_bytes = (audio_backend_ == AudioBackendKind::Ndsp)
                ? (static_cast<size_t>(VID_NDSP_BUFS) * VID_NDSP_FRAMES *
                   std::max<uint16_t>(1, wav_channels_) * sizeof(int16_t))
                : (2 * VID_BUF_BYTES);
            audio_mem_ = static_cast<int16_t*>(linearAlloc(audio_bytes));
            if (audio_mem_) {
                if (audio) audio->stopMusic(0); // stop BGM only after WAV & buffer are ready
                float vol = audio ? audio->getMusicVolume() : 1.0f;
                if (audio_backend_ == AudioBackendKind::Ndsp) {
                    wav_ok_ = true;
                    {
                        AudioDeviceGuard device;
                        ndspChnSetInterp(VIDEO_CH, NDSP_INTERP_LINEAR);
                        ndspChnSetFormat(VIDEO_CH, wav_channels_ == 2 ? NDSP_FORMAT_STEREO_PCM16
                                                                      : NDSP_FORMAT_MONO_PCM16);
                        ndspChnSetRate(VIDEO_CH, static_cast<float>(wav_rate_));
                        float mix[12] = {0};
                        mix[0] = mix[1] = vol;
                        ndspChnSetMix(VIDEO_CH, mix);
                    }
                    for (int i = 0; i < VID_NDSP_BUFS; ++i) {
                        if (!refillAudio(i)) break;
                    }
                } else if (audio_backend_ == AudioBackendKind::Csnd) {
                    csnd_ch_l_ = audio->csndVideoChL();
                    csnd_ch_r_ = audio->csndVideoChR();
                    if (csnd_ch_l_ >= 0) {
                        memset(audio_mem_, 0, 2 * VID_BUF_BYTES);
                        wav_ok_ = true;
                        refillCsndHalf(0);
                        refillCsndHalf(1);
                        uint8_t* ring_l = reinterpret_cast<uint8_t*>(audio_mem_);
                        uint8_t* ring_r = ring_l + VID_CSND_RING_BYTES;
                        AudioDeviceGuard device;
                        u32 flags = SOUND_REPEAT | SOUND_FORMAT_16BIT | SOUND_LINEAR_INTERP;
                        if (wav_channels_ == 2 && csnd_ch_r_ >= 0) {
                            csndPlaySound(csnd_ch_l_, flags, wav_rate_, vol, -1.0f,
                                          ring_l, ring_l, static_cast<u32>(VID_CSND_RING_BYTES));
                            csndPlaySound(csnd_ch_r_, flags, wav_rate_, vol, +1.0f,
                                          ring_r, ring_r, static_cast<u32>(VID_CSND_RING_BYTES));
                        } else {
                            csndPlaySound(csnd_ch_l_, flags, wav_rate_, vol, 0.0f,
                                          ring_l, ring_l, static_cast<u32>(VID_CSND_RING_BYTES));
                        }
                        csnd_start_tick_ = svcGetSystemTick();
                        csnd_last_half_ = 0;
                        csnd_drain_halves_ = 0;
                    }
                }
            }
        }
    } else if (audio && audio->isAudioAvailable()) {
        audio->stopMusic(0);
    }

    s32 main_prio = 0x30;
    svcGetThreadPriority(&main_prio, CUR_THREAD_HANDLE);
    s32 dec_prio = std::min<s32>(main_prio + 1, 0x3F);
    decode_thread_ = threadCreate(decodeThreadEntry, this, 32 * 1024, dec_prio, 2, false);
    if (decode_thread_) {
        decode_core_ = 2;
    } else {
        APT_SetAppCpuTimeLimit(80);
        cpu_limit_raised_ = true;
        decode_thread_ = threadCreate(decodeThreadEntry, this, 32 * 1024, dec_prio, 1, false);
        if (decode_thread_) {
            decode_core_ = 1;
        } else {
            decode_thread_ = threadCreate(decodeThreadEntry, this, 32 * 1024, dec_prio, -2, false);
            if (decode_thread_) decode_core_ = -2;
        }
    }
    if (decode_thread_) {
        thread_started_ = true;
        LightEvent_Signal(&req_event_);
    }

    start_ms_ = osGetTime();
    current_frame_ = 0xFFFFFFFFu;
    playing_ = true;
    opened_for_log_ = true;
    progress_ = 0.0f;
    return true;
}

size_t VideoPlayer::decodeWavFrames(int16_t* dst_pcm, size_t max_frames) {
    if (!wav_fp_ || audio_eos_) return 0;
    size_t total_frames = 0;

    if (wav_format_ == 0x0011 && wav_channels_ == 2 && wav_block_align_ >= 8) {
        if (block_scratch_.size() < wav_block_align_) block_scratch_.resize(wav_block_align_);
        while (total_frames + 1 + ((wav_block_align_ - 8) / 8) * 8 <= max_frames) {
            uint32_t rem = (wav_cursor_ < wav_data_size_) ? (wav_data_size_ - wav_cursor_) : 0;
            if (rem < wav_block_align_) { audio_eos_ = true; break; }
            size_t n = fread(block_scratch_.data(), 1, wav_block_align_, wav_fp_);
            if (n < wav_block_align_) { audio_eos_ = true; break; }
            wav_cursor_ += static_cast<uint32_t>(n);
            total_frames += decodeStereoImaBlock(
                block_scratch_.data(), wav_block_align_,
                dst_pcm + total_frames * 2, max_frames - total_frames);
        }
    } else {
        uint8_t* dst = reinterpret_cast<uint8_t*>(dst_pcm);
        size_t want = max_frames * wav_channels_ * sizeof(int16_t);
        size_t got = 0;
        while (got < want) {
            uint32_t rem = (wav_cursor_ < wav_data_size_) ? (wav_data_size_ - wav_cursor_) : 0;
            if (rem == 0) { audio_eos_ = true; break; }
            size_t chunk = (want - got < rem) ? (want - got) : rem;
            size_t n = fread(dst + got, 1, chunk, wav_fp_);
            if (n == 0) { audio_eos_ = true; break; }
            got += n;
            wav_cursor_ += static_cast<uint32_t>(n);
        }
        total_frames = got / (wav_channels_ * sizeof(int16_t));
    }
    return total_frames;
}

bool VideoPlayer::refillAudio(int idx) {
    if (!wav_fp_ || !audio_mem_ || audio_eos_) return false;
    int16_t* dst_pcm = audio_mem_ + static_cast<size_t>(idx) * VID_NDSP_FRAMES * wav_channels_;
    size_t total_frames = decodeWavFrames(dst_pcm, VID_NDSP_FRAMES);

    if (total_frames == 0) return false;
    abuf_start_[idx] = queued_samples_;
    queued_samples_ += total_frames;
    memset(&abufs_[idx], 0, sizeof(ndspWaveBuf));
    abufs_[idx].data_vaddr = dst_pcm;
    abufs_[idx].nsamples = static_cast<u32>(total_frames);
    abufs_[idx].looping = false;
    AudioDeviceGuard device;
    DSP_FlushDataCache(dst_pcm, total_frames * wav_channels_ * sizeof(int16_t));
    ndspChnWaveBufAdd(VIDEO_CH, &abufs_[idx]);
    return true;
}

void VideoPlayer::pumpAudioNdsp() {
    if (!wav_ok_ || audio_backend_ != AudioBackendKind::Ndsp) return;
    LightLock_Lock(&audio_lock_);
    if (!audio_eos_) {
        for (int i = 0; i < VID_NDSP_BUFS; ++i) {
            if (abufs_[i].status == NDSP_WBUF_DONE) {
                if (!refillAudio(i)) break;
            }
        }
    }
    LightLock_Unlock(&audio_lock_);
}

bool VideoPlayer::refillCsndHalf(int half_idx) {
    if (!audio_mem_) return false;
    int16_t* ring_l = audio_mem_;
    int16_t* ring_r = reinterpret_cast<int16_t*>(reinterpret_cast<uint8_t*>(audio_mem_) + VID_CSND_RING_BYTES);
    int16_t* dst_l = ring_l + half_idx * VID_BUF_SAMPLES;
    int16_t* dst_r = ring_r + half_idx * VID_BUF_SAMPLES;
    bool stereo_ch = (wav_channels_ == 2 && csnd_ch_r_ >= 0);

    size_t total_frames = 0;
    if (!audio_eos_ && wav_fp_) {
        if (wav_channels_ == 2) {
            if (interleave_scratch_.size() < VID_BUF_SAMPLES * 2) {
                interleave_scratch_.resize(VID_BUF_SAMPLES * 2);
            }
            total_frames = decodeWavFrames(interleave_scratch_.data(), VID_BUF_SAMPLES);
            if (stereo_ch) {
                for (size_t i = 0; i < total_frames; ++i) {
                    dst_l[i] = interleave_scratch_[i * 2 + 0];
                    dst_r[i] = interleave_scratch_[i * 2 + 1];
                }
            } else {
                for (size_t i = 0; i < total_frames; ++i) {
                    int32_t mix = (static_cast<int32_t>(interleave_scratch_[i * 2 + 0]) +
                                   static_cast<int32_t>(interleave_scratch_[i * 2 + 1])) >> 1;
                    dst_l[i] = static_cast<int16_t>(mix);
                }
            }
        } else {
            total_frames = decodeWavFrames(dst_l, VID_BUF_SAMPLES);
        }
    }

    if (total_frames < VID_BUF_SAMPLES) {
        size_t rem = VID_BUF_SAMPLES - total_frames;
        memset(dst_l + total_frames, 0, rem * sizeof(int16_t));
        if (stereo_ch) {
            memset(dst_r + total_frames, 0, rem * sizeof(int16_t));
        }
    }

    AudioDeviceGuard device;
    CSND_FlushDataCache(dst_l, VID_BUF_SAMPLES * sizeof(int16_t));
    if (stereo_ch) {
        CSND_FlushDataCache(dst_r, VID_BUF_SAMPLES * sizeof(int16_t));
    }
    return total_frames > 0;
}

void VideoPlayer::onSuspend() {
    if (playing_ && !suspended_) {
        suspended_ = true;
        suspend_ms_ = osGetTime();
        suspend_tick_ = svcGetSystemTick();
        if (wav_ok_) {
            AudioDeviceGuard device;
            if (audio_backend_ == AudioBackendKind::Ndsp) {
                ndspChnSetPaused(VIDEO_CH, true);
            } else if (audio_backend_ == AudioBackendKind::Csnd) {
                csnd_suspend_tick_ = suspend_tick_;
                if (csnd_ch_l_ >= 0) CSND_SetPlayState(static_cast<u32>(csnd_ch_l_), 0);
                if (wav_channels_ == 2 && csnd_ch_r_ >= 0) CSND_SetPlayState(static_cast<u32>(csnd_ch_r_), 0);
                csndExecCmds(true);
            }
        }
    }
}

void VideoPlayer::onResume() {
    if (playing_ && suspended_) {
        uint64_t now = osGetTime();
        if (now > suspend_ms_) start_ms_ += (now - suspend_ms_);
        u64 now_tick = svcGetSystemTick();
        if (eos_seen_ && now_tick > suspend_tick_) {
            eos_tick_ += (now_tick - suspend_tick_);
        }
        suspended_ = false;
        if (wav_ok_) {
            AudioDeviceGuard device;
            if (audio_backend_ == AudioBackendKind::Ndsp) {
                ndspChnSetPaused(VIDEO_CH, false);
            } else if (audio_backend_ == AudioBackendKind::Csnd) {
                if (now_tick > csnd_suspend_tick_) csnd_start_tick_ += (now_tick - csnd_suspend_tick_);
                if (csnd_ch_l_ >= 0) CSND_SetPlayState(static_cast<u32>(csnd_ch_l_), 1);
                if (wav_channels_ == 2 && csnd_ch_r_ >= 0) CSND_SetPlayState(static_cast<u32>(csnd_ch_r_), 1);
                csndExecCmds(true);
            }
        }
    }
}

void VideoPlayer::update() {
    if (!playing_ || !vid_fp_) return;
    if (suspended_) return;

    u64 elapsed = osGetTime() - start_ms_;

    // Keep the audio stream fed until the WAV is exhausted and track audio master clock.
    u64 audio_elapsed_ms = elapsed;
    if (wav_ok_) {
        if (audio_backend_ == AudioBackendKind::Ndsp) {
            if (!thread_started_) {
                pumpAudioNdsp();
            }
            if (wav_rate_ > 0) {
                LightLock_Lock(&audio_lock_);
                uint64_t samples = last_clock_samples_;
                {
                    AudioDeviceGuard device;
                    u16 seq = ndspChnGetWaveBufSeq(VIDEO_CH);
                    u32 pos = ndspChnGetSamplePos(VIDEO_CH);
                    bool matched = false;
                    for (int i = 0; i < VID_NDSP_BUFS; ++i) {
                        if (abufs_[i].status == NDSP_WBUF_PLAYING && abufs_[i].sequence_id == seq) {
                            u32 clamped_pos = std::min<u32>(pos, abufs_[i].nsamples);
                            samples = abuf_start_[i] + static_cast<uint64_t>(clamped_pos);
                            if (samples > last_clock_samples_) last_clock_samples_ = samples;
                            else samples = last_clock_samples_;
                            eos_seen_ = false;
                            matched = true;
                            break;
                        }
                    }
                    if (!matched && audio_eos_ && !ndspChnIsPlaying(VIDEO_CH)) {
                        if (!eos_seen_) {
                            eos_seen_ = true;
                            eos_tick_ = svcGetSystemTick();
                        }
                        u64 now_tick = svcGetSystemTick();
                        u64 extra_samples = (now_tick >= eos_tick_)
                            ? (((now_tick - eos_tick_) * static_cast<u64>(wav_rate_)) / SYSCLOCK_ARM11)
                            : 0;
                        samples = last_clock_samples_ + extra_samples;
                    }
                }
                LightLock_Unlock(&audio_lock_);

                audio_elapsed_ms = (samples * 1000ULL) / wav_rate_;
                // Blend/clamp within 250ms of wall clock so startup buffer prefill doesn't lag video.
                if (elapsed > audio_elapsed_ms + 250) audio_elapsed_ms = elapsed;
            }
        } else if (audio_backend_ == AudioBackendKind::Csnd) {
            u64 now_tick = svcGetSystemTick();
            u64 elapsed_ticks = (now_tick >= csnd_start_tick_) ? (now_tick - csnd_start_tick_) : 0;
            u64 played_samples = (elapsed_ticks * static_cast<u64>(wav_rate_)) / SYSCLOCK_ARM11;
            if (wav_rate_ > 0) {
                audio_elapsed_ms = (played_samples * 1000u) / wav_rate_;
            }
            int cur_half = static_cast<int>((played_samples / VID_BUF_SAMPLES) & 1u);
            if (cur_half != csnd_last_half_) {
                int finished_half = csnd_last_half_;
                csnd_last_half_ = cur_half;
                if (!audio_eos_) {
                    refillCsndHalf(finished_half);
                } else {
                    refillCsndHalf(finished_half);
                    csnd_drain_halves_++;
                    if (csnd_drain_halves_ >= 2) {
                        stopAudio();
                        wav_ok_ = false;
                    }
                }
            }
        }
    }

    elapsed_ms_ = static_cast<uint32_t>(audio_elapsed_ms);
    progress_ = (duration_ms_ > 0)
        ? std::min(1.0f, static_cast<float>(audio_elapsed_ms) / static_cast<float>(duration_ms_))
        : 1.0f;

    if (audio_elapsed_ms >= duration_ms_ || duration_ms_ == 0) {
        playing_ = false;
        stopAudio();
        return;
    }

    // ---- Master-clock frame request + 6-slot lookahead + zero-stall GPU upload ----
    uint32_t frame = static_cast<uint32_t>((audio_elapsed_ms * fps_) / 1000u);
    if (frame >= frame_count_) frame = frame_count_ - 1;

    uint32_t r_frame = 0xFFFFFFFFu;
    int upload_idx = -1;
    if (thread_started_) {
        LightLock_Lock(&lock_);
        if (frame != requested_frame_) {
            requested_frame_ = frame;
            LightEvent_Signal(&req_event_);
        }
        // Pick the exact requested frame if decoded; otherwise the freshest ready frame <= frame.
        uint32_t best_f = 0;
        for (int i = 0; i < kSlots; ++i) {
            if (!slots_[i].ready) continue;
            uint32_t sf = slots_[i].frame;
            if (sf == frame) {
                upload_idx = i;
                r_frame = sf;
                break;
            }
            if (sf <= frame && (upload_idx < 0 || sf > best_f)) {
                upload_idx = i;
                best_f = sf;
                r_frame = sf;
            }
        }
        if (upload_idx >= 0 && r_frame == uploaded_frame_) {
            upload_idx = -1;
        }
        if (upload_idx >= 0) {
            // Pin the slot while DMA transfers it to VRAM so decodeLoop cannot evict it.
            pinned_slot_ = upload_idx;
        }
        LightLock_Unlock(&lock_);
    } else if (frame != uploaded_frame_) {
        if (decodeFrameToBuffer(frame, linear_buf_[0])) {
            r_frame = frame;
            upload_idx = 0;
        }
    }

    if (upload_idx >= 0 && r_frame != 0xFFFFFFFFu) {
        GSPGPU_FlushDataCache(linear_buf_[upload_idx], static_cast<size_t>(tex_w_) * tex_h_ * sizeof(uint16_t));
        C3D_SyncDisplayTransfer(
            reinterpret_cast<u32*>(linear_buf_[upload_idx]), GX_BUFFER_DIM(tex_w_, tex_h_),
            reinterpret_cast<u32*>(tex_.data),                GX_BUFFER_DIM(tex_w_, tex_h_),
            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
            GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB565) |
            GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) |
            GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
        uploaded_frame_ = r_frame;
        current_frame_ = r_frame;
        frames_shown_++;
        if (r_frame != frame) frames_late_++;
    }
}

void VideoPlayer::decodeThreadEntry(void* arg) {
    static_cast<VideoPlayer*>(arg)->decodeLoop();
}

void VideoPlayer::decodeLoop() {
    for (;;) {
        pumpAudioNdsp();

        uint32_t target = 0xFFFFFFFFu;
        int dst_idx = -1;

        LightLock_Lock(&lock_);
        bool stop = thread_stop_;
        uint32_t req = requested_frame_;
        if (!stop && req != 0xFFFFFFFFu && req < frame_count_) {
            // Find first missing frame in lookahead window [req, req + kSlots).
            uint32_t limit = std::min<uint32_t>(frame_count_, req + static_cast<uint32_t>(kSlots));
            for (uint32_t f = req; f < limit; ++f) {
                bool have = false;
                for (int i = 0; i < kSlots; ++i) {
                    if (slots_[i].ready && slots_[i].frame == f) { have = true; break; }
                }
                if (!have) { target = f; break; }
            }
            if (target != 0xFFFFFFFFu) {
                // Pick an empty slot or evict the oldest frame < req (skipping pinned_slot_).
                for (int i = 0; i < kSlots; ++i) {
                    if (i == pinned_slot_) continue;
                    if (!slots_[i].ready) { dst_idx = i; break; }
                }
                if (dst_idx < 0) {
                    uint32_t worst_f = 0xFFFFFFFFu;
                    for (int i = 0; i < kSlots; ++i) {
                        if (i == pinned_slot_) continue;
                        if (slots_[i].frame < req && (dst_idx < 0 || slots_[i].frame < worst_f)) {
                            dst_idx = i;
                            worst_f = slots_[i].frame;
                        }
                    }
                    if (dst_idx < 0) {
                        uint32_t max_f = 0;
                        for (int i = 0; i < kSlots; ++i) {
                            if (i == pinned_slot_) continue;
                            if (slots_[i].frame > max_f) {
                                max_f = slots_[i].frame;
                                dst_idx = i;
                            }
                        }
                    }
                }
                if (dst_idx >= 0) {
                    slots_[dst_idx].ready = false;
                    slots_[dst_idx].frame = 0xFFFFFFFFu;
                }
            }
        }
        LightLock_Unlock(&lock_);

        if (stop) break;

        if (target != 0xFFFFFFFFu && dst_idx >= 0) {
            if (decodeFrameToBuffer(target, linear_buf_[dst_idx])) {
                LightLock_Lock(&lock_);
                slots_[dst_idx].frame = target;
                slots_[dst_idx].ready = true;
                LightLock_Unlock(&lock_);
                continue;
            }
        }
        if (!LightEvent_TryWait(&req_event_)) {
            svcSleepThread(10000000LL);
        }
    }
}

bool VideoPlayer::decodeFrameToBuffer(uint32_t frame, uint16_t* dst_buf) {
    if (!dst_buf || !vid_fp_ || frame >= frame_count_) return false;
    u64 t0 = svcGetSystemTick();
    uint32_t off = frame_off_[frame];
    uint32_t sz  = frame_sz_[frame];
    if (sz == 0) return false;
    frame_buf_.resize(sz);
    if (fseek(vid_fp_, static_cast<long>(off), SEEK_SET) != 0) return false;
    if (fread(frame_buf_.data(), 1, sz, vid_fp_) != sz) return false;

    jpeg_decompress_struct cinfo;
    JpegErrorMgr jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpegErrorExit;
    jerr.pub.output_message = [](j_common_ptr) {};
    jerr.pub.emit_message = [](j_common_ptr, int) {};
    if (setjmp(jerr.jmp)) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, frame_buf_.data(), static_cast<unsigned long>(sz));
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    cinfo.out_color_space = JCS_RGB;
    cinfo.dct_method = JDCT_IFAST;
    cinfo.do_fancy_upsampling = FALSE;
    cinfo.do_block_smoothing = FALSE;
    if (half_idct_) {
        cinfo.scale_num = 1;
        cinfo.scale_denom = 2;
    }
    jpeg_start_decompress(&cinfo);

    const uint32_t out_w = cinfo.output_width;
    const uint32_t out_h = cinfo.output_height;
    if (out_w == 0 || out_h == 0 || out_w > tex_w_ || out_h > tex_h_ ||
        cinfo.output_components != 3) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    if (row_buf_.size() < static_cast<size_t>(out_w) * 3) {
        row_buf_.resize(static_cast<size_t>(out_w) * 3);
    }

    while (cinfo.output_scanline < out_h) {
        JSAMPROW rp = row_buf_.data();
        jpeg_read_scanlines(&cinfo, &rp, 1);
        uint32_t y = cinfo.output_scanline - 1;
        const uint8_t* px = row_buf_.data();
        uint16_t* row_out = dst_buf + static_cast<size_t>(y) * tex_w_;
        for (uint32_t x = 0; x < out_w; ++x) {
            uint16_t r = px[x * 3 + 0];
            uint16_t g = px[x * 3 + 1];
            uint16_t b = px[x * 3 + 2];
            row_out[x] = static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    u64 dt = svcGetSystemTick() - t0;
    if (dt > max_dec_ticks_) max_dec_ticks_ = dt;
    return true;
}

void VideoPlayer::draw(float /*sx*/) {
    if (!tex_init_ || current_frame_ == 0xFFFFFFFFu) return;
    float scale_x = 400.0f / static_cast<float>(dec_w_);
    float scale_y = 240.0f / static_cast<float>(dec_h_);
    C2D_DrawImageAt(img_, 0.0f, 0.0f, 0.5f, nullptr, scale_x, scale_y);
}

void VideoPlayer::stopAudio() {
    if (!wav_ok_) return;
    AudioDeviceGuard device;
    if (audio_backend_ == AudioBackendKind::Ndsp) {
        ndspChnWaveBufClear(VIDEO_CH);
    } else if (audio_backend_ == AudioBackendKind::Csnd) {
        if (csnd_ch_l_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_ch_l_), 0);
        if (csnd_ch_r_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_ch_r_), 0);
        csndExecCmds(true);
    }
}

void VideoPlayer::close() {
    if (opened_for_log_) {
        double max_dec_ms = (static_cast<double>(max_dec_ticks_) * 1000.0) / static_cast<double>(SYSCLOCK_ARM11);
        zato::logLine("[video] fps=%u shown=%u late=%u max_dec_ms=%.1f core=%d",
                      static_cast<unsigned>(fps_), static_cast<unsigned>(frames_shown_),
                      static_cast<unsigned>(frames_late_), max_dec_ms, decode_core_);
        opened_for_log_ = false;
    }
    if (thread_started_ && decode_thread_) {
        LightLock_Lock(&lock_);
        thread_stop_ = true;
        LightEvent_Signal(&req_event_);
        LightLock_Unlock(&lock_);
        threadJoin(decode_thread_, U64_MAX);
        threadFree(decode_thread_);
        decode_thread_ = nullptr;
        thread_started_ = false;
    }
    if (cpu_limit_raised_) {
        APT_SetAppCpuTimeLimit(30);
        cpu_limit_raised_ = false;
    }
    stopAudio();
    if (vid_fp_)  { fclose(vid_fp_);   vid_fp_  = nullptr; }
    if (wav_fp_)  { fclose(wav_fp_);   wav_fp_  = nullptr; }
    if (audio_mem_) { linearFree(audio_mem_); audio_mem_ = nullptr; }
    for (int i = 0; i < kSlots; ++i) {
        if (linear_buf_[i]) { linearFree(linear_buf_[i]); linear_buf_[i] = nullptr; }
        slots_[i].frame = 0xFFFFFFFFu;
        slots_[i].ready = false;
    }
    pinned_slot_ = -1;
    if (tex_init_)  { C3D_TexDelete(&tex_); tex_init_ = false; }

    frame_off_.clear();
    frame_sz_.clear();
    frame_buf_.clear();
    row_buf_.clear();
    block_scratch_.clear();
    interleave_scratch_.clear();
    memset(abufs_, 0, sizeof(abufs_));
    memset(abuf_start_, 0, sizeof(abuf_start_));

    frame_count_ = 0;
    duration_ms_ = 0;
    current_frame_ = 0xFFFFFFFFu;
    wav_ok_ = false;
    audio_eos_ = false;
    wav_cursor_ = 0;
    queued_samples_ = 0;
    elapsed_ms_ = 0;
    last_clock_samples_ = 0;
    eos_tick_ = 0;
    eos_seen_ = false;
    playing_ = false;
    suspended_ = false;
    progress_ = 0.0f;
    audio_ = nullptr;
    audio_backend_ = AudioBackendKind::None;
    csnd_ch_l_ = -1;
    csnd_ch_r_ = -1;
    csnd_drain_halves_ = 0;
    decode_core_ = -1;
    frames_shown_ = 0;
    frames_late_ = 0;
    max_dec_ticks_ = 0;
}

} // namespace zato
