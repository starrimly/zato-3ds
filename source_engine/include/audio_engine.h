#pragma once
#include "zato_types.h"
#include <atomic>
#include <string>
#include <vector>

namespace zato {

struct AudioDeviceGuard {
    AudioDeviceGuard();
    ~AudioDeviceGuard();
    AudioDeviceGuard(const AudioDeviceGuard&) = delete;
    AudioDeviceGuard& operator=(const AudioDeviceGuard&) = delete;
};

enum class AudioBackendKind : uint8_t {
    None = 0,
    Ndsp = 1,
    Csnd = 2,
};

/**
 * Dual-backend audio engine (NDSP primary + CSND automatic fallback):
 * - Primary (NDSP): BGM on channel 0, SFX on channels 3..6, Video on channel 2.
 * - Fallback (CSND): Used automatically when ndspInit() fails (e.g. missing
 *   sdmc:/3ds/dspfirm.cdc), streaming decoded PCM16 via ring buffers with zero
 *   external file requirements.
 * - Tiered linear heap allocation: always preserves BGM buffer; SFX pool
 *   gracefully degrades from 4 -> 2 -> 1 slots on memory-constrained Old 3DS.
 * - Hooks APT suspend/resume so sleep/wake never underruns or desyncs.
 */
class AudioEngine {
public:
    bool init();
    void shutdown();
    void update();

    AudioBackendKind backendKind() const { return backend_; }
    bool isAudioAvailable() const { return backend_ != AudioBackendKind::None; }
    const char* backendName() const;
    int csndVideoChL() const { return csnd_vid_ch_l_; }
    int csndVideoChR() const { return csnd_vid_ch_r_; }
    int sfxSlotCount() const { return sfx_slot_count_; }

    void setManifest(std::vector<std::string> manifest);
    const std::string& trackName(uint32_t audio_id) const;
    uint32_t currentMusic() const { return current_bgm_; }

    bool playMusic(uint32_t audio_id, uint32_t fade_ms = 500, bool loop = true);
    void stopMusic(uint32_t fade_ms = 500);
    void playSound(uint32_t audio_id, float gain = 1.f);
    void stopSound(uint32_t fade_ms = 0);

    void setMusicVolume(float vol);
    void setSoundVolume(float vol);
    float getMusicVolume() const { return music_vol_; }
    float getSoundVolume() const { return sound_vol_; }

    void onSuspend();
    void onResume();

    float musicLevel() const;
    bool streamThreadActive() const;
    bool musicFileOpen() const;
    uint32_t getUnderrunCount() const { return underrun_count_; }

private:
    static void bgmStreamThreadEntry(void* arg);
    bool initNdsp();
    bool initCsnd();
    void applyMusicVolume();
    void doStopMusic();
    void doStopMusicLocked();
    void pumpBgm();

    AudioBackendKind backend_ = AudioBackendKind::None;
    bool     initialized_ = false;
    bool     suspended_   = false;
    float    music_vol_   = 0.85f;
    float    sound_vol_   = 1.00f;
    float    music_gain_  = 1.0f;
    float    fade_target_ = 1.0f;
    float    fade_rate_   = 1000.0f;
    bool     stop_pending_ = false;
    uint32_t current_bgm_ = 0xFFFFFFFF;
    std::atomic<uint32_t> underrun_count_{0};
    int      sfx_slot_count_ = 0;
    int      csnd_bgm_ch_l_  = -1;
    int      csnd_bgm_ch_r_  = -1;
    int      csnd_vid_ch_l_  = -1;
    int      csnd_vid_ch_r_  = -1;
    std::vector<std::string> manifest_;
};

} // namespace zato
