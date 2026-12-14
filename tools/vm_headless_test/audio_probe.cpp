// Exercise the production decoder and both buffer writers with device calls stubbed.
#include <cstdlib>
#include <fstream>
#include <set>
#include <3ds.h>
using s32 = int32_t;
enum { NDSP_WBUF_QUEUED=1, NDSP_WBUF_PLAYING=2, NDSP_OUTPUT_STEREO=0,
       NDSP_INTERP_LINEAR, NDSP_FORMAT_STEREO_PCM16, NDSP_FORMAT_MONO_PCM16,
       SOUND_ONE_SHOT, SOUND_REPEAT, SOUND_FORMAT_16BIT, SOUND_LINEAR_INTERP,
       CUR_THREAD_HANDLE, CSND_NUM_CHANNELS=32, csndChannels=0 };
#define BIT(n) (1u << (n))
#define U64_MAX UINT64_MAX
inline void* linearAlloc(size_t n) { return malloc(n); }
inline void linearFree(void* p) { free(p); }
inline Thread threadCreate(...) { return nullptr; }
inline int LightLock_Init(...) { return 0; }
inline int LightLock_Lock(...) { return 0; }
inline int LightLock_Unlock(...) { return 0; }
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
inline int ndspInit(...) { return 0; }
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

#include "../../source_engine/src/audio_engine.cpp"

int main() {
    using namespace zato;
    static_assert(BGM_BUFFERS == 4 && PCM_BUF_SAMPLES == 4068 && CSND_RING_HALF_SAMPLES == 16272);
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
        fclose(st.fp);
        printf("%s zero_padding=%zu\n", name.c_str(), padding);
        if (padding) return 1;
    }
    if (tracks.size() != 38) return 1;
    puts("[GATE2] BGM tracks=38 halves=760 NDSP=4x4068 CSND=16272 zero_padding=0");
}
