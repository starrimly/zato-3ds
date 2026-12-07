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
 * - Streams the companion 24kHz stereo IMA-ADPCM WAV on its own NDSP channel.
 * - libjpeg is wrapped with a setjmp-based error manager so a single corrupt
 *   frame can never crash the app.
 */
class VideoPlayer {
public:
    VideoPlayer() = default;
    ~VideoPlayer();

    bool open(const char* zvid_path, const char* wav_path, AudioEngine* audio);
    void update();
    void draw(float sx);
    void close();

    // HOME/合盖休眠补偿：暂停时冻住画面与音频，恢复时平移起始时间轴
    // 以避免恢复后按挂起时长一次性跳帧。
    void onSuspend();
    void onResume();

    bool isPlaying() const { return playing_; }
    float progress() const { return progress_; }

private:
    bool decodeFrame(const uint8_t* data, uint32_t size);
    bool refillAudio(int idx);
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
    uint32_t current_frame_ = 0xFFFFFFFFu;
    bool     playing_      = false;
    float    progress_     = 0.0f;
    u64      start_ms_    = 0;
    uint64_t suspend_ms_  = 0;
    bool     suspended_   = false;
    std::vector<uint8_t> frame_buf_;
    std::vector<uint8_t> row_buf_;

    // ---- GPU (verified PICA200 constants) ----
    C3D_Tex  tex_{};
    bool     tex_init_     = false;
    uint32_t* linear_buf_  = nullptr;
    Tex3DS_SubTexture subtex_{};
    C2D_Image img_{};

    // ---- Audio (own NDSP channel) ----
    AudioEngine* audio_ = nullptr;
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
};

} // namespace zato
