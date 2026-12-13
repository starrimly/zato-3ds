#pragma once
#include "3ds.h"
#include <cstring>
#include <cmath>

struct C3D_Tex {
    u16 width = 0;
    u16 height = 0;
    int fmt = 0;
    void* data = nullptr;
};
struct C3D_RenderTarget {};
struct C2D_SpriteSheet_s;
typedef C2D_SpriteSheet_s* C2D_SpriteSheet;
struct Tex3DS_SubTexture {
    u16 width = 0;
    u16 height = 0;
    float left = 0, top = 0, right = 1, bottom = 1;
};
struct C2D_Image {
    C3D_Tex* tex = nullptr;
    const Tex3DS_SubTexture* subtex = nullptr;
};
struct C2D_ImageTint { float alpha = 1; };
enum gfxScreen_t { GFX_TOP = 0, GFX_BOTTOM = 1 };
enum gfx3dSide_t { GFX_LEFT = 0, GFX_RIGHT = 1 };
enum { GPU_RGBA8 = 0, GPU_ETC1 = 1, GPU_ETC1A4 = 2, GPU_A8 = 3 };
#define C2D_Color32(r,g,b,a) (((u32)(a)<<24)|((u32)(b)<<16)|((u32)(g)<<8)|(u32)(r))

enum { GPU_NEAREST = 0 };
inline void C3D_TexSetFilter(C3D_Tex*, int, int) {}
inline C2D_SpriteSheet C2D_SpriteSheetLoad(const char* path) {
    if (!strstr(path, "/font/")) return reinterpret_cast<C2D_SpriteSheet>(2);
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    fclose(f);
    static int dummy;
    return reinterpret_cast<C2D_SpriteSheet>(&dummy);
}
inline void C2D_SpriteSheetFree(C2D_SpriteSheet) {}
inline C2D_Image C2D_SpriteSheetGetImage(C2D_SpriteSheet sheet, int) {
    if (sheet == reinterpret_cast<C2D_SpriteSheet>(2)) {
        static C3D_Tex tex{256,256};
        static Tex3DS_SubTexture st{150,240};
        return {&tex, &st};
    }
    static C3D_Tex tex{1024,1024};
    static Tex3DS_SubTexture st{1024,1024};
    return {&tex, &st};
}
inline void C2D_PlainImageTint(C2D_ImageTint*, u32, float) {}
inline int portrait_draws = 0, draw_count = 0;
inline float min_opacity = 1;
inline void C2D_DrawImageAt(C2D_Image img, float,float,float z, const C2D_ImageTint* tint,float,float) {
    ++draw_count;
    if (img.subtex->width == 150 && z > .1f && z < .56f && tint) {
        ++portrait_draws;
        if (tint->alpha < min_opacity) min_opacity = tint->alpha;
    }
}
inline int C2D_SpriteSheetCount(C2D_SpriteSheet) { return 1; }
inline C2D_SpriteSheet C2D_SpriteSheetLoadFromMem(const void*,size_t) {return reinterpret_cast<C2D_SpriteSheet>(2);}
inline void C2D_AlphaImageTint(C2D_ImageTint* tint, float a) { tint->alpha = a; }
inline void C2D_DrawRectSolid(float,float,float,float,float,u32) { ++draw_count; }
inline void C2D_DrawTriangle(float,float,u32,float,float,u32,float,float,u32,float) { ++draw_count; }
inline C3D_RenderTarget* C2D_CreateScreenTarget(int,int) { static C3D_RenderTarget t; return &t; }
inline void C2D_Fini() {}
inline void C2D_Init(int) {}
inline void C2D_Prepare() {}
inline void C2D_SceneBegin(C3D_RenderTarget*) {}
inline void C2D_TargetClear(C3D_RenderTarget*,u32) {}
enum { C3D_DEFAULT_CMDBUF_SIZE=0, C3D_FRAME_SYNCDRAW=1 };
inline void C3D_RenderTargetDelete(C3D_RenderTarget*) {}
inline void C3D_Init(int) {}
inline void C3D_Fini() {}
inline void C3D_FrameBegin(int) { draw_count=0; portrait_draws=0; min_opacity=1; }
inline void C3D_FrameEnd(int) {}
inline void C3D_FrameSync() {}
inline u8* gfxGetFramebuffer(gfxScreen_t,gfx3dSide_t,u16*,u16*) { return nullptr; }
