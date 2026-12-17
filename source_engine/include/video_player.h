#pragma once
#include "audio_engine.h"
#include <3ds.h>
#include <citro2d.h>
#include <tex3ds.h>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace zato {

/**
 * Hardware-accelerated ZVID intro video player.
 * - Decodes Baseline JPEG frames (400x240 @ 30fps) on a background decode
 *   thread with a 6-slot lookahead ring buffer.
 * - Uploads RGB565 pixels into a 512x256 C3D_Tex via a linear buffer +
 *   GSPGPU_FlushDataCache + C3D_SyncDisplayTransfer (PICA200 hardware path).
 * - Streams the companion 24kHz stereo IMA-ADPCM WAV via NDSP channel 2
 *   (4x4096-frame ring pumped on the background thread, hardware sample-pos
 *   master clock) or CSND ring-buffer channels (matching AudioEngine's backend).
 * - libjpeg is wrapped with a setjmp-based error manager so a single corrupt
 *   frame can never crash the app.
 */
class VideoPlayer {
public:
    VideoPlayer() = default;
    ~VideoPlayer();

    bool open(const char* zvid_path, const char* wav_path, AudioEngine* audio, bool half_idct = false);
    void update();
    void draw(float sx);
    void close();

    void onSuspend();
    void onResume();

    bool isPlaying() const { return playing_; }
    uint32_t elapsedMs() const { return elapsed_ms_; }
    float progress() const { return progress_; }

    int openFiles() const { return int(vid_fp_ != nullptr) + int(wav_fp_ != nullptr); }
    bool workerActive() const { return decode_thread_ != nullptr; }
private:
    static constexpr int kSlots = 6;
    static constexpr int kNdspBufs = 4;

    static void decodeThreadEntry(void* arg);
    void decodeLoop();
    bool decodeFrameToBuffer(uint32_t frame, uint16_t* dst_buf);
    size_t decodeWavFrames(int16_t* dst_pcm, size_t max_frames);
    bool refillAudio(int idx);
    void pumpAudioNdsp();
    bool refillCsndHalf(int half_idx);
    void stopAudio();

    // ---- ZVID container ----
    FILE*    vid_fp_ = nullptr;
    std::vector<uint32_t> frame_off_;
    std::vector<uint32_t> frame_sz_;
    uint32_t frame_count_  = 0;
    uint32_t duration_ms_  = 0;
    uint16_t fps_          = 30;
    uint16_t width_        = 400;
    uint16_t height_       = 240;
    uint16_t tex_w_        = 512;
    uint16_t tex_h_        = 256;
    uint16_t dec_w_        = 400;
    uint16_t dec_h_        = 240;
    bool     half_idct_    = false;
    uint32_t current_frame_ = 0xFFFFFFFFu;
    bool     playing_      = false;
    uint32_t elapsed_ms_ = 0;
    float    progress_     = 0.0f;
    u64      start_ms_    = 0;
    uint64_t suspend_ms_  = 0;
    u64      suspend_tick_ = 0;
    bool     suspended_   = false;
    std::vector<uint8_t> frame_buf_;
    std::vector<uint8_t> row_buf_;

    // ---- GPU (verified PICA200 RGB565 + 6-slot ring buffer) ----
    struct DecodedSlot {
        uint32_t frame = 0xFFFFFFFFu;
        bool     ready = false;
    };
    C3D_Tex  tex_{};
    bool     tex_init_     = false;
    uint16_t* linear_buf_[kSlots] = {};
    DecodedSlot slots_[kSlots]{};
    int      pinned_slot_     = -1;
    uint32_t requested_frame_ = 0xFFFFFFFFu;
    uint32_t uploaded_frame_  = 0xFFFFFFFFu;
    Thread   decode_thread_   = nullptr;
    LightLock lock_{};
    LightEvent req_event_{};
    bool     thread_stop_     = false;
    bool     thread_started_  = false;
    bool     cpu_limit_raised_ = false;
    int      decode_core_     = -1;
    Tex3DS_SubTexture subtex_{};
    C2D_Image img_{};

    // ---- Telemetry ----
    bool     opened_for_log_ = false;
    uint32_t frames_shown_   = 0;
    uint32_t frames_late_    = 0;
    uint64_t max_dec_ticks_  = 0;

    // ---- Audio (NDSP ch2 or CSND fallback) ----
    AudioEngine* audio_ = nullptr;
    AudioBackendKind audio_backend_ = AudioBackendKind::None;
    LightLock audio_lock_{};
    FILE*    wav_fp_ = nullptr;
    uint16_t wav_format_     = 1;
    uint16_t wav_channels_    = 2;
    uint16_t wav_block_align_ = 1024;
    uint32_t wav_rate_        = 24000;
    uint32_t wav_data_offset_ = 44;
    uint32_t wav_data_size_   = 0;
    uint32_t wav_cursor_      = 0;
    bool     wav_ok_    = false;
    bool     audio_eos_ = false;
    ndspWaveBuf abufs_[kNdspBufs]{};
    uint64_t abuf_start_[kNdspBufs]{};
    uint64_t queued_samples_     = 0;
    uint64_t last_clock_samples_ = 0;
    u64      eos_tick_           = 0;
    bool     eos_seen_           = false;
    int16_t* audio_mem_ = nullptr;
    std::vector<uint8_t> block_scratch_;
    std::vector<int16_t> interleave_scratch_;
    int      csnd_ch_l_ = -1;
    int      csnd_ch_r_ = -1;
    u64      csnd_start_tick_ = 0;
    u64      csnd_suspend_tick_ = 0;
    int      csnd_last_half_ = 0;
    int      csnd_drain_halves_ = 0;
};

} // namespace zato
