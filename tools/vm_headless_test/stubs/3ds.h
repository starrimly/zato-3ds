#pragma once
#include <cstdint>
#include <cstdio>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t Result;

#define R_SUCCEEDED(res) ((res) >= 0)
#define R_FAILED(res) ((res) < 0)
#define SYSCLOCK_ARM11 268111856.0
enum { KEY_A=1, KEY_B=2, KEY_DRIGHT=1<<4, KEY_DLEFT=1<<5, KEY_X=1<<10 };

enum {
    CFG_MODEL_3DS = 0,
    CFG_MODEL_3DSXL = 1,
    CFG_MODEL_N3DS = 2,
    CFG_MODEL_2DS = 3,
    CFG_MODEL_N3DSXL = 4,
    CFG_MODEL_N2DSXL = 5,
};

enum { NDSP_WBUF_DONE = 3 };
struct ndspWaveBuf {
    const void* data_vaddr = nullptr;
    u32 nsamples = 0;
    bool looping = false;
    int status = 0;
};

inline Result APT_CheckNew3DS(bool* out) { if (out) *out = true; return 0; }
inline Result cfguInit() { return 0; }
inline void cfguExit() {}
inline Result CFGU_GetSystemModel(u8* out) { if (out) *out = CFG_MODEL_N3DSXL; return 0; }
inline u64 osGetTime() { return 0; }
inline u64 svcGetSystemTick() { return 0; }
inline void svcOutputDebugString(const char*, int) {}

using Thread = void*;
struct LightLock {};
struct LightEvent {};
inline void gfxInitDefault() {}
inline void gfxExit() {}
enum class TestDisplay { Unknown, Mono, Stereo, Wide };
inline TestDisplay testDisplay = TestDisplay::Unknown;
inline float testSlider = 1.f;
inline void gfxSet3D(bool on) { testDisplay = on ? TestDisplay::Stereo : TestDisplay::Mono; }
inline void gfxSetWide(bool on) { testDisplay = on ? TestDisplay::Wide : TestDisplay::Mono; }
inline void gspWaitForVBlank() {}
inline float osGet3DSliderState() { return testSlider; }
