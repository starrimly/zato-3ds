#pragma once
#include "3ds.h"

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
struct C2D_ImageTint {};
enum gfxScreen_t { GFX_TOP = 0, GFX_BOTTOM = 1 };
enum gfx3dSide_t { GFX_LEFT = 0, GFX_RIGHT = 1 };
enum { GPU_RGBA8 = 0, GPU_ETC1 = 1, GPU_ETC1A4 = 2, GPU_A8 = 3 };
#define C2D_Color32(r,g,b,a) (((u32)(a)<<24)|((u32)(b)<<16)|((u32)(g)<<8)|(u32)(r))
