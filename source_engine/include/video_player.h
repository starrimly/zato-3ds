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
 * - Decodes one Baseline JPEG frame (400x240) only when the 20fps frame number
 *   changes, driven by osGetTime() elapsed milliseconds.
 * - Uploads RGBA8 pixels into a 512x256 C3D_Tex via a linear buffer +
 *   GSPGPU_FlushDataCache + C3D_SyncDisplayTransfer (PICA200 hardware path).
 * - Streams the companion 24kHz stereo IMA-ADPCM WAV via NDSP channel 2 or
 *   CSND ring-buffer channels (matching AudioEngine's active backend).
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
    float progress() const { return progress_; }

private:
    static void decodeThreadEntry(void* arg);
    void decodeLoop();
    bool decodeFrameToBuffer(uint32_t frame, uint16_t* dst_buf);
    size_t decodeWavFrames(int16_t* dst_pcm, size_t max_frames);
    bool refillAudio(int idx);
    bool refillCsndHalf(int half_idx);
    void stopAudio();

    // ---- ZVID container ----
    FILE*    vid_fp_ = nullptr;
    std::vector<uint32_t> frame_off_;
    std::vector<uint32_t> frame_sz_;
    uint32_t frame_count_  = 0;
    uint32_t duration_ms_  = 0;
    uint16_t fps_          = 20;
    uint16_t width_        = 400;
    uint16_t height_       = 240;
    uint16_t tex_w_        = 512;
    uint16_t tex_h_        = 256;
    uint16_t dec_w_        = 400;
    uint16_t dec_h_        = 240;
    bool     half_idct_    = false;
    uint32_t current_frame_ = 0xFFFFFFFFu;
    bool     playing_      = false;
    float    progress_     = 0.0f;
    u64      start_ms_    = 0;
    uint64_t suspend_ms_  = 0;
    bool     suspended_   = false;
    uint64_t audio_samples_played_ = 0;
    std::vector<uint8_t> frame_buf_;
    std::vector<uint8_t> row_buf_;

    // ---- GPU (verified PICA200 RGB565 + 4-slot ring buffer) ----
    struct DecodedSlot {
        uint32_t frame = 0xFFFFFFFFu;
        bool     ready = false;
    };
    C3D_Tex  tex_{};
    bool     tex_init_     = false;
    uint16_t* linear_buf_[4] = {nullptr, nullptr, nullptr, nullptr};
    DecodedSlot slots_[4]{};
    uint32_t requested_frame_ = 0xFFFFFFFFu;
    uint32_t uploaded_frame_  = 0xFFFFFFFFu;
    u64      last_ndsp_done_tick_ = 0;
    Thread   decode_thread_   = nullptr;
    LightLock lock_{};
    LightEvent req_event_{};
    bool     thread_stop_     = false;
    bool     thread_started_  = false;
    Tex3DS_SubTexture subtex_{};
    C2D_Image img_{};

    // ---- Audio (NDSP ch2 or CSND fallback) ----
    AudioEngine* audio_ = nullptr;
    AudioBackendKind audio_backend_ = AudioBackendKind::None;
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
    ndspWaveBuf abufs_[2]{};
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
