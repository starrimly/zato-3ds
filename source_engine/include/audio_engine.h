#pragma once
#include "zato_types.h"
#include <string>
#include <vector>

namespace zato {

/**
 * Hardware-accelerated NDSP streaming BGM + one-shot SFX audio engine.
 * - BGM (channel 0): 24 kHz stereo 4-bit IMA-ADPCM streaming with volume fades
 * - SFX (channels 3..6): 4-voice concurrent IMA-ADPCM / PCM16 pool
 * - Video (channel 2) is owned by VideoPlayer and never touched here
 * - Non-looping BGM finishes cleanly at EOF without underrun inflation
 * - Hooks APT_HookType suspend/resume so sleep/wake never underruns
 */
class AudioEngine {
public:
    bool init();
    void shutdown();
    void update();

    void setManifest(std::vector<std::string> manifest);
    const std::string& trackName(uint32_t audio_id) const;
    uint32_t currentMusic() const { return current_bgm_; }

    void playMusic(uint32_t audio_id, uint32_t fade_ms = 500, bool loop = true);
    void stopMusic(uint32_t fade_ms = 500);
    void playSound(uint32_t audio_id);
    void stopSound(uint32_t fade_ms = 0);

    void setMusicVolume(float vol);
    void setSoundVolume(float vol);
    float getMusicVolume() const { return music_vol_; }
    float getSoundVolume() const { return sound_vol_; }

    void onSuspend();
    void onResume();

    uint32_t getUnderrunCount() const { return underrun_count_; }

private:
    void applyMusicVolume();
    void doStopMusic();

    bool     initialized_ = false;
    bool     suspended_   = false;
    float    music_vol_   = 0.85f;
    float    sound_vol_   = 1.00f;
    float    music_gain_  = 1.0f;
    float    fade_target_ = 1.0f;
    float    fade_rate_   = 1000.0f;
    bool     stop_pending_ = false;
    uint32_t current_bgm_ = 0xFFFFFFFF;
    uint32_t underrun_count_ = 0;
    std::vector<std::string> manifest_;
};

} // namespace zato
