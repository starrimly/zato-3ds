#pragma once
#include <3ds.h>
#include <cstdint>

namespace zato {

/**
 * Immutable runtime hardware profile detected once at boot (ADR-001).
 * Distinguishes all 6 3DS/2DS models so Old 3DS/2DS never receive N3DS-only
 * speedup calls, Old 2DS disables 800x240 wide mode, and Old 2DS / New 2DS XL
 * disable stereoscopic 3D while New 2DS XL retains 800x240 wide support.
 */
struct HardwareProfile {
    bool    is_new_3ds    = false;
    uint8_t sys_model     = 0;
    bool    supports_wide = true;
    bool    supports_3d   = true;
    bool    has_zl_zr     = false;

    static HardwareProfile detect() {
        HardwareProfile hw;
        bool n3ds = false;
        if (R_SUCCEEDED(APT_CheckNew3DS(&n3ds))) {
            hw.is_new_3ds = n3ds;
        }
        u8 model = 0;
        if (R_SUCCEEDED(cfguInit())) {
            CFGU_GetSystemModel(&model);
            cfguExit();
        }
        hw.sys_model     = model;
        hw.supports_wide = (model != CFG_MODEL_2DS);
        hw.supports_3d   = (model != CFG_MODEL_2DS && model != CFG_MODEL_N2DSXL);
        hw.has_zl_zr     = hw.is_new_3ds;
        return hw;
    }

    const char* modelName() const {
        switch (sys_model) {
            case CFG_MODEL_3DS:    return "Old 3DS";
            case CFG_MODEL_3DSXL:  return "Old 3DS XL";
            case CFG_MODEL_N3DS:   return "New 3DS";
            case CFG_MODEL_2DS:    return "Old 2DS";
            case CFG_MODEL_N3DSXL: return "New 3DS XL";
            case CFG_MODEL_N2DSXL: return "New 2DS XL";
            default:               return is_new_3ds ? "New 3DS" : "Old 3DS";
        }
    }

    // Tiered resource budgets (ADR-001 / ADR-006 / B-16)
    bool     compactTier()      const { return !is_new_3ds; }
    bool     videoHalfIdct()    const { return !is_new_3ds; }
    uint32_t texCacheMaxSlots() const { return is_new_3ds ? 40u : 16u; }
    size_t   texCacheMaxBytes() const { return is_new_3ds ? (20u * 1024u * 1024u) : (8u * 1024u * 1024u); }
    int      maxSnowParticles() const { return is_new_3ds ? 470 : 150; }
};

} // namespace zato
