// Exercise the production decoder and both buffer writers with device calls stubbed.
#include <cstdlib>
#include <fstream>
#include <set>
#include <3ds.h>
using s32 = int32_t;
enum { NDSP_WBUF_QUEUED=1, NDSP_WBUF_PLAYING=2, NDSP_OUTPUT_STEREO=0,
       NDSP_INTERP_LINEAR, NDSP_FORMAT_STEREO_PCM16, NDSP_FORMAT_MONO_PCM16,
       SOUND_ONE_SHOT, SOUND_REPEAT, SOUND_FORMAT_16BIT, SOUND_LINEAR_INTERP,
       CUR_THREAD_HANDLE, CSND_NUM_CHANNELS=32, csndChannels=0xff00 };
#define CSND_TIMER(n) (0x3FEC3FCu / (n))
#define BIT(n) (1u << (n))
#define U64_MAX UINT64_MAX
inline void* linearAlloc(size_t n) { return malloc(n); }
inline void linearFree(void* p) { free(p); }
inline Thread threadCreate(...) { return nullptr; }
inline int LightLock_Init(...) { return 0; }
inline int LightLock_Lock(...) { return 0; }
inline int LightLock_Unlock(...) { return 0; }
inline unsigned ndspChnGetSamplePos(int) { return 0; }
inline int ndspChnSetMix(...) { return 0; }
inline int CSND_SetVol(...) { return 0; }
inline int CSND_VOL(...) { return 0; }
inline int csndExecCmds(...) { return 0; }
inline int ndspChnWaveBufClear(...) { return 0; }
inline int CSND_SetPlayStateR(...) { return 0; }
inline int csndIsPlaying(...) { return 0; }
inline int DSP_FlushDataCache(...) { return 0; }
inline int ndspChnWaveBufAdd(...) { return 0; }
inline int CSND_FlushDataCache(...) { return 0; }
inline int ndspInit(...) { return -1; }
inline int ndspSetOutputMode(...) { return 0; }
inline int ndspChnSetInterp(...) { return 0; }
inline int ndspChnSetFormat(...) { return 0; }
inline int ndspChnSetRate(...) { return 0; }
inline int ndspExit(...) { return 0; }
inline int csndInit(...) { return 0; }
inline int csndExit(...) { return 0; }
inline int svcSleepThread(...) { return 0; }
inline int svcGetThreadPriority(...) { return 0; }
inline int threadJoin(...) { return 0; }
inline int threadFree(...) { return 0; }
inline int csndPlaySound(...) { return 0; }
inline int ndspChnSetPaused(...) { return 0; }
inline int CSND_SetPlayState(...) { return 0; }

static u64 probeTick = 0;
#define svcGetSystemTick() probeTick
#include "../../source_engine/src/audio_engine.cpp"
#undef svcGetSystemTick

int main() {
    using namespace zato;
    const int16_t stereo[] = {-8192,8192,-8192,8192}, silence[4] = {};
    if (pcmRms(stereo,4) != 8192 || pcmRms(silence,4) || pcmRms(stereo,4,silence) != 5792) return 1;
    static_assert(BGM_BUFFERS == 6 && PCM_BUF_SAMPLES == 4068 && CSND_RING_HALF_SAMPLES == 16272);
    const u64 ticks = u64(SYSCLOCK_ARM11) * 7200;
    AudioEngine engine;
    if (!engine.init()) return 1;
    publishLevel(8192);
    if (engine.musicLevel()<=0) return 1;
    probeTick=70ULL<<18;
    if (engine.musicLevel()!=0) return 1;
    probeTick=0;
    engine.setManifest({"baked_romfs/snd/ambi9_mp3.wav"});
    if (!engine.playMusic(0, 0, true) || g_bgm.csnd_ticks_per_frame != 11168) return 1;
    // Two hours of simulated timer ticks, with a separate integer clock oracle.
    for (; probeTick < ticks; probeTick += u64(SYSCLOCK_ARM11) / 100) {
        engine.update();
        const u64 played = probeTick / 11168;
        const u64 expected = played > 512 ? (played - 512) / 4068 : 0;
        if (g_bgm.csnd_refilled != expected || engine.getUnderrunCount()) return 1;
    }
    engine.onSuspend();
    const u64 before = g_bgm.csnd_refilled;
    probeTick += u64(SYSCLOCK_ARM11) * 300;
    engine.onResume();
    engine.update();
    if (g_bgm.csnd_refilled > before+1 || engine.getUnderrunCount()) return 1;
    probeTick += u64(SYSCLOCK_ARM11) * 2;
    engine.update();
    if (!engine.getUnderrunCount()) return 1;
    // Wake one sample before wrap. Slot zero is too close to overwrite.
    engine.stopMusic(0);
    if (!engine.playMusic(0, 0, true)) return 1;
    const auto missed = engine.getUnderrunCount();
    probeTick = g_bgm.csnd_start_tick + (CSND_RING_SAMPLES - 1) * 11168ULL;
    engine.update();
    if (engine.getUnderrunCount() != missed + 1 || g_bgm.csnd_refilled != 2) return 1;
    engine.stopMusic(0);
    if (engine.musicLevel()!=0 || !engine.playMusic(0,0,false) || g_bgm.loop) return 1;
    engine.onSuspend();
    if (engine.musicLevel()!=0) return 1;
    engine.onResume();
    engine.stopMusic(0);
    if (engine.currentMusic()!=0xffffffffu || engine.musicFileOpen()) return 1;
    engine.shutdown();
    LightLock_Init(&g_device_lock);
    StreamState queue;
    for (auto& buf : queue.bufs) buf.status = NDSP_WBUF_DONE;
    if (!queueEmpty(queue)) return 1;
    queue.bufs[3].status = NDSP_WBUF_QUEUED;
    if (queueEmpty(queue)) return 1;
    std::set<std::string> tracks;
    std::ifstream list("tools/vm_headless_test/bgm_tracks.txt");
    std::string name;
    while (std::getline(list, name)) {
        if (!name.empty() && name.back() == '\r') name.pop_back();
        if (!tracks.insert(name).second) return 1;
        StreamState st;
        st.fp = fopen(("baked_romfs/snd/" + name).c_str(), "rb");
        if (!st.fp || !parseWav(st.fp, st.wav) || st.wav.channels != 2 ||
            st.wav.block_align != 1024 || st.wav.format_tag != 17 || st.wav.sample_rate != 24000 ||
            !st.wav.data_size || st.wav.data_size % 1024) {
            fprintf(stderr, "Invalid BGM %s\n", name.c_str());
            return 1;
        }
        st.playing = st.loop = true;
        std::vector<uint8_t> mem(CSND_RING_BYTES * 2);
        st.linear_mem = mem.data();
        for (int i=0; i<BGM_BUFFERS; ++i)
            if (!fillNdspBuffer(st,i) || st.bufs[i].nsamples != PCM_BUF_SAMPLES) return 1;
        // Force a loop boundary inside the first half even on long tracks.
        st.cursor = st.wav.data_size - 1024;
        if (fseek(st.fp, st.wav.data_offset + st.cursor, SEEK_SET)) return 1;
        size_t padding = 0;
        for (int i=0; i<20; ++i)
            padding += CSND_RING_HALF_SAMPLES - fillCsndHalf(st, i%2, true);
        // Compare one full revolution against the original half writers.
        const auto expected = mem;
        const size_t rewind_bytes = (CSND_RING_SAMPLES / 1017) * st.wav.block_align;
        st.cursor = (st.cursor + st.wav.data_size - rewind_bytes % st.wav.data_size) % st.wav.data_size;
        if (fseek(st.fp, st.wav.data_offset + st.cursor, SEEK_SET)) return 1;
        std::fill(mem.begin(), mem.end(), 0);
        for (size_t pos=0; pos<CSND_RING_SAMPLES; pos+=CSND_CHUNK)
            if (fillCsndSpan(st,pos,CSND_CHUNK,true)!=CSND_CHUNK) return 1;
        if (mem != expected) return 1;
        fclose(st.fp);
        printf("%s zero_padding=%zu\n", name.c_str(), padding);
        if (padding) return 1;
    }
    if (tracks.size() != 38) return 1;
    puts("[GATE2] BGM tracks=38 halves=760 NDSP=6x4068 CSND=16272 zero_padding=0");
}
