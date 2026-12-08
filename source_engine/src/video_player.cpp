#include "video_player.h"
#include <algorithm>
#include <csetjmp>
#include <cstring>
#include <jpeglib.h>

namespace zato {

namespace {

constexpr int VIDEO_CH = 2; // BGM=0 / SFX=3..6 are owned by AudioEngine
constexpr size_t VID_BUF_SAMPLES = 16384; // stereo sample frames per NDSP buffer / CSND half-ring
constexpr size_t VID_BUF_BYTES   = VID_BUF_SAMPLES * 4; // 64 KiB
constexpr size_t VID_CSND_RING_SAMPLES = VID_BUF_SAMPLES * 2; // 32768 mono samples
constexpr size_t VID_CSND_RING_BYTES   = VID_CSND_RING_SAMPLES * sizeof(int16_t); // 64 KiB per channel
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
    audio_samples_played_ = 0;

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

    // ---- GPU resources (verified PICA200 constants) ----
    if (!C3D_TexInit(&tex_, tex_w_, tex_h_, GPU_RGBA8)) {
        fclose(vid_fp_); vid_fp_ = nullptr; frame_off_.clear(); frame_sz_.clear();
        return false;
    }
    tex_init_ = true;
    C3D_TexSetFilter(&tex_, GPU_LINEAR, GPU_LINEAR);

    const size_t buf_bytes = static_cast<size_t>(tex_w_) * tex_h_ * 4;
    linear_buf_ = static_cast<uint32_t*>(linearAlloc(buf_bytes));
    if (!linear_buf_) {
        close();
        return false;
    }
    memset(linear_buf_, 0, buf_bytes);

    subtex_ = { dec_w_, dec_h_, 0.0f, 1.0f,
                static_cast<float>(dec_w_) / static_cast<float>(tex_w_),
                1.0f - (static_cast<float>(dec_h_) / static_cast<float>(tex_h_)) };
    img_ = { &tex_, &subtex_ };

    row_buf_.resize(static_cast<size_t>(dec_w_) * 3 + 16);
    frame_buf_.reserve(64 * 1024);

    // ---- companion audio (NDSP ch2 or CSND fallback; silent if backend==None) ----
    audio_ = audio;
    audio_backend_ = audio ? audio->backendKind() : AudioBackendKind::None;
    if (wav_path && audio_backend_ != AudioBackendKind::None) {
        wav_fp_ = fopen(wav_path, "rb");
        if (wav_fp_ && parseWav(wav_fp_, wav_format_, wav_channels_, wav_rate_,
                                wav_block_align_, wav_data_offset_, wav_data_size_)) {
            fseek(wav_fp_, wav_data_offset_, SEEK_SET);
            audio_mem_ = static_cast<int16_t*>(linearAlloc(2 * VID_BUF_BYTES));
            if (audio_mem_) {
                if (audio) audio->stopMusic(0); // stop BGM only after WAV & buffer are ready
                float vol = audio ? audio->getMusicVolume() : 1.0f;
                if (audio_backend_ == AudioBackendKind::Ndsp) {
                    wav_ok_ = true;
                    ndspChnSetInterp(VIDEO_CH, NDSP_INTERP_LINEAR);
                    ndspChnSetFormat(VIDEO_CH, wav_channels_ == 2 ? NDSP_FORMAT_STEREO_PCM16
                                                                  : NDSP_FORMAT_MONO_PCM16);
                    ndspChnSetRate(VIDEO_CH, static_cast<float>(wav_rate_));
                    float mix[12] = {0};
                    mix[0] = mix[1] = vol;
                    ndspChnSetMix(VIDEO_CH, mix);
                    refillAudio(0);
                    refillAudio(1);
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

    start_ms_ = osGetTime();
    current_frame_ = 0xFFFFFFFFu;
    playing_ = true;
    progress_ = 0.0f;
    return true;
}

size_t VideoPlayer::decodeWavFrames(int16_t* dst_pcm, size_t max_frames) {
    if (!wav_fp_ || audio_eos_) return 0;
    size_t total_frames = 0;

    if (wav_format_ == 0x0011 && wav_channels_ == 2 && wav_block_align_ >= 8) {
        if (block_scratch_.size() < wav_block_align_) block_scratch_.resize(wav_block_align_);
        while (total_frames + 1024 <= max_frames) {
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
    int16_t* dst_pcm = audio_mem_ + idx * VID_BUF_SAMPLES * wav_channels_;
    size_t total_frames = decodeWavFrames(dst_pcm, VID_BUF_SAMPLES);

    if (total_frames == 0) return false;
    memset(&abufs_[idx], 0, sizeof(ndspWaveBuf));
    abufs_[idx].data_vaddr = dst_pcm;
    abufs_[idx].nsamples = static_cast<u32>(total_frames);
    abufs_[idx].looping = false;
    DSP_FlushDataCache(dst_pcm, total_frames * wav_channels_ * sizeof(int16_t));
    ndspChnWaveBufAdd(VIDEO_CH, &abufs_[idx]);
    return true;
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
        if (wav_ok_) {
            if (audio_backend_ == AudioBackendKind::Ndsp) {
                ndspChnSetPaused(VIDEO_CH, true);
            } else if (audio_backend_ == AudioBackendKind::Csnd) {
                csnd_suspend_tick_ = svcGetSystemTick();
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
        suspended_ = false;
        if (wav_ok_) {
            if (audio_backend_ == AudioBackendKind::Ndsp) {
                ndspChnSetPaused(VIDEO_CH, false);
            } else if (audio_backend_ == AudioBackendKind::Csnd) {
                u64 now_tick = svcGetSystemTick();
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
            for (int i = 0; i < 2; ++i) {
                if (abufs_[i].status == NDSP_WBUF_DONE) {
                    audio_samples_played_ += abufs_[i].nsamples;
                    if (!audio_eos_) refillAudio(i);
                }
            }
            if (wav_rate_ > 0) {
                audio_elapsed_ms = (audio_samples_played_ * 1000u) / wav_rate_;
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

    progress_ = (duration_ms_ > 0)
        ? std::min(1.0f, static_cast<float>(audio_elapsed_ms) / static_cast<float>(duration_ms_))
        : 1.0f;

    if (audio_elapsed_ms >= duration_ms_ || duration_ms_ == 0) {
        playing_ = false;
        stopAudio();
        return;
    }

    // Master-clock frame number; automatically skips intermediate frames if decoding falls behind.
    uint32_t frame = static_cast<uint32_t>((audio_elapsed_ms * fps_) / 1000u);
    if (frame >= frame_count_) frame = frame_count_ - 1;
    if (frame == current_frame_) return;
    current_frame_ = frame;

    uint32_t off = frame_off_[frame];
    uint32_t sz  = frame_sz_[frame];
    if (sz == 0) return;
    frame_buf_.resize(sz);
    if (fseek(vid_fp_, static_cast<long>(off), SEEK_SET) != 0) return;
    if (fread(frame_buf_.data(), 1, sz, vid_fp_) != sz) return;
    decodeFrame(frame_buf_.data(), sz);
}

bool VideoPlayer::decodeFrame(const uint8_t* data, uint32_t size) {
    if (!linear_buf_) return false;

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
    jpeg_mem_src(&cinfo, data, static_cast<unsigned long>(size));
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    cinfo.out_color_space = JCS_RGB;
    if (half_idct_) {
        cinfo.scale_num = 1;
        cinfo.scale_denom = 2;
        cinfo.dct_method = JDCT_IFAST;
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
        uint32_t stride = tex_w_;
        for (uint32_t x = 0; x < out_w; ++x) {
            uint8_t r = px[x * 3 + 0];
            uint8_t g = px[x * 3 + 1];
            uint8_t b = px[x * 3 + 2];
            linear_buf_[y * stride + x] =
                (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) |
                (static_cast<uint32_t>(b) << 8) | 0xFFu;
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    GSPGPU_FlushDataCache(linear_buf_, static_cast<size_t>(tex_w_) * tex_h_ * 4);
    C3D_SyncDisplayTransfer(
        reinterpret_cast<u32*>(linear_buf_), GX_BUFFER_DIM(tex_w_, tex_h_),
        reinterpret_cast<u32*>(tex_.data),    GX_BUFFER_DIM(tex_w_, tex_h_),
        GX_TRANSFER_FLIP_VERT(1) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
        GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
        GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
        GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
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
    if (audio_backend_ == AudioBackendKind::Ndsp) {
        ndspChnWaveBufClear(VIDEO_CH);
    } else if (audio_backend_ == AudioBackendKind::Csnd) {
        if (csnd_ch_l_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_ch_l_), 0);
        if (csnd_ch_r_ >= 0) CSND_SetPlayStateR(static_cast<u32>(csnd_ch_r_), 0);
        csndExecCmds(true);
    }
}

void VideoPlayer::close() {
    stopAudio();
    if (vid_fp_)  { fclose(vid_fp_);   vid_fp_  = nullptr; }
    if (wav_fp_)  { fclose(wav_fp_);   wav_fp_  = nullptr; }
    if (audio_mem_) { linearFree(audio_mem_); audio_mem_ = nullptr; }
    if (linear_buf_) { linearFree(linear_buf_); linear_buf_ = nullptr; }
    if (tex_init_)  { C3D_TexDelete(&tex_); tex_init_ = false; }

    frame_off_.clear();
    frame_sz_.clear();
    frame_buf_.clear();
    row_buf_.clear();
    block_scratch_.clear();
    interleave_scratch_.clear();
    memset(abufs_, 0, sizeof(abufs_));

    frame_count_ = 0;
    duration_ms_ = 0;
    current_frame_ = 0xFFFFFFFFu;
    wav_ok_ = false;
    audio_eos_ = false;
    wav_cursor_ = 0;
    playing_ = false;
    suspended_ = false;
    progress_ = 0.0f;
    audio_ = nullptr;
    audio_backend_ = AudioBackendKind::None;
    csnd_ch_l_ = -1;
    csnd_ch_r_ = -1;
    csnd_drain_halves_ = 0;
}

} // namespace zato
