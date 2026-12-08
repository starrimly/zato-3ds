#include "audio_engine.h"
#include "hardware_profile.h"
#include "renderer.h"
#include "script_vm.h"
#include "ui_strings.h"
#include "util.h"
#include "video_player.h"
#include <3ds.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

using namespace zato;

namespace {

zato::AudioEngine* g_audio_ptr = nullptr;
zato::VideoPlayer* g_video_ptr = nullptr;
aptHookCookie g_apt_cookie;
bool g_request_exit = false;  // T05: safe exit back to the HOME menu.

// ---- boot / diagnostic logging (sdmc:/3ds/zato-3ds/audit_log.txt) ----------
void ensureLogDir() {
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/zato-3ds", 0777);
    mkdir("sdmc:/3ds/zato-3ds/saves", 0777);
}

void logBootStep(const char* msg) {
    ensureLogDir();
    FILE* f = fopen("sdmc:/3ds/zato-3ds/audit_log.txt", "a");
    if (!f) return;
    fprintf(f, "[ZATO-3DS BOOT] %s\n", msg);
    fclose(f);
    zato::logLine("[boot] %s", msg);
}

void writeAuditLog(const zato::RenderState& st, const zato::UiState& ui,
                   const zato::AudioEngine& audio, const zato::Renderer& renderer) {
    ensureLogDir();
    FILE* f = fopen("sdmc:/3ds/zato-3ds/audit_log.txt", "a");
    if (!f) return;
    fprintf(f,
            "[ZATO-3DS] mode=%d chapter=%s bgm=%s fps=%.1f frame_ms=%.2f "
            "p50=%.2f p95=%.2f p99=%.2f tex_hit=%.1f%% tex_mb=%.2f "
            "lang=%d backend=%s audio_underruns=%lu music_vol=%.2f sound_vol=%.2f\n",
            static_cast<int>(ui.mode), st.current_chapter.c_str(),
            st.current_bgm_name.c_str(), st.fps, st.frame_ms,
            st.frame_p50_ms, st.frame_p95_ms, st.frame_p99_ms,
            renderer.cacheHitRate(),
            static_cast<float>(renderer.cacheBytes()) / (1024.0f * 1024.0f),
            static_cast<int>(st.lang_mode),
            audio.backendName(),
            static_cast<unsigned long>(audio.getUnderrunCount()),
            audio.getMusicVolume(), audio.getSoundVolume());
    fclose(f);
}

void aptHookCallback(APT_HookType hook, void* /*param*/) {
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP) {
        if (g_audio_ptr) g_audio_ptr->onSuspend();
        if (g_video_ptr) g_video_ptr->onSuspend();
    } else if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) {
        if (g_audio_ptr) g_audio_ptr->onResume();
        if (g_video_ptr) g_video_ptr->onResume();
    }
}

// ---- helpers ---------------------------------------------------------------
void cycleLanguage(zato::RenderState& st, const zato::UiText& ui, zato::ScriptVM& vm, int dir) {
    int next = (static_cast<int>(st.lang_mode) + 3 + dir) % 3;
    st.lang_mode = static_cast<zato::LangMode>(next);
    vm.showToast(ui.get(UI_TOAST_LANG, st.lang_mode));
    vm.saveSettings();
}

void toggleDock(zato::RenderState& st, const zato::UiText& ui, zato::ScriptVM& vm) {
    st.subtitle_dock = (st.subtitle_dock == zato::SubtitleDock::TOP_SCREEN)
                           ? zato::SubtitleDock::BOTTOM_SCREEN
                           : zato::SubtitleDock::TOP_SCREEN;
    vm.showToast(ui.get(st.subtitle_dock == zato::SubtitleDock::TOP_SCREEN ? UI_DOCK_TOP : UI_DOCK_BOTTOM,
                        st.lang_mode));
    vm.saveSettings();
}

void applySettingsCursor(zato::RenderState& st, zato::AudioEngine& audio,
                         zato::Renderer& renderer, zato::ScriptVM& vm, int dir) {
    if (st.menu_cursor == 0) {
        int next = (static_cast<int>(st.lang_mode) + 3 + dir) % 3;
        st.lang_mode = static_cast<zato::LangMode>(next);
    } else if (st.menu_cursor == 1) {
        st.subtitle_dock = (st.subtitle_dock == zato::SubtitleDock::TOP_SCREEN)
                               ? zato::SubtitleDock::BOTTOM_SCREEN
                               : zato::SubtitleDock::TOP_SCREEN;
    } else if (st.menu_cursor == 2) {
        st.bottom_style = (st.bottom_style == 0) ? 1 : 0;
    } else if (st.menu_cursor == 3) {
        st.font_size = (st.font_size == 0) ? 1 : 0;
    } else if (st.menu_cursor == 4) {
        st.depth_level = static_cast<uint8_t>((st.depth_level + 3 + dir) % 3);
        st.stereo_depth = (st.depth_level == 0) ? 0.6f : (st.depth_level == 2 ? 1.35f : 1.0f);
    } else if (st.menu_cursor == 5) {
        st.screen_mode = (st.screen_mode == 0) ? 1 : 0;
        renderer.applyConfig(st);
    } else if (st.menu_cursor == 6) {
        audio.setMusicVolume(audio.getMusicVolume() + dir * 0.1f);
        st.music_vol = audio.getMusicVolume();
    } else if (st.menu_cursor == 7) {
        audio.setSoundVolume(audio.getSoundVolume() + dir * 0.1f);
        st.sound_vol = audio.getSoundVolume();
    } else if (st.menu_cursor == 8) {
        constexpr float kAutoMin = 0.2f, kAutoMax = 5.0f;
        st.auto_delay = std::clamp(st.auto_delay + dir * 0.1f, kAutoMin, kAutoMax);
    }
    vm.saveSettings();
}

// Keep the 3x3 gallery grid, selection cursor and top-screen preview in sync.
void syncGallerySelection(zato::UiState& ui, const zato::ScriptVM& vm) {
    const zato::GalleryData& gal = vm.gallery();
    const int total = static_cast<int>(gal.entries.size());
    if (total <= 0) {
        ui.gallery_cursor = 0;
        ui.gallery_scroll = 0;
        ui.gallery_tex = zato::kNoTex;
        ui.gallery_locked = true;
        return;
    }
    constexpr int kVisible = 9; // 3 cols x 3 rows
    ui.gallery_cursor = std::clamp(ui.gallery_cursor, 0, total - 1);
    if (ui.gallery_cursor < ui.gallery_scroll) {
        ui.gallery_scroll = (ui.gallery_cursor / 3) * 3;
    } else if (ui.gallery_cursor >= ui.gallery_scroll + kVisible) {
        ui.gallery_scroll = ((ui.gallery_cursor / 3) - 2) * 3;
    }
    ui.gallery_scroll = std::clamp(ui.gallery_scroll, 0, std::max(0, total - kVisible));
    const int cur = ui.gallery_cursor;
    const bool unlocked = cur < static_cast<int>(gal.unlocked.size()) && gal.unlocked[cur] != 0;
    ui.gallery_tex = unlocked ? gal.entries[cur].tex : zato::kNoTex;
    ui.gallery_locked = !unlocked;
}

} // namespace

int main(int /*argc*/, char* /*argv*/[]) {
    const zato::HardwareProfile hw = zato::HardwareProfile::detect();
    if (hw.is_new_3ds) osSetSpeedupEnable(true);
    zato::logInit();
    ensureLogDir();
    {
        char hwmsg[96];
        snprintf(hwmsg, sizeof(hwmsg), "start hw=%s n3ds=%d wide=%d 3d=%d",
                 hw.modelName(), hw.is_new_3ds ? 1 : 0,
                 hw.supports_wide ? 1 : 0, hw.supports_3d ? 1 : 0);
        logBootStep(hwmsg);
    }
    Result rc = romfsInit();
    if (R_FAILED(rc)) {
        char rcmsg[48];
        snprintf(rcmsg, sizeof(rcmsg), "romfsInit FAILED 0x%08lX", static_cast<unsigned long>(rc));
        logBootStep(rcmsg);
    } else {
        logBootStep("romfsInit ok");
    }

    zato::AudioEngine  audio;
    zato::Renderer     renderer;
    zato::ScriptVM     vm;
    zato::UiText       ui_text;
    zato::UiState      ui;
    zato::SlotInfo     slots[13];
    zato::VideoPlayer  video_player;
    g_video_ptr = &video_player;

    if (!ui_text.load("romfs:")) {
        logBootStep("UiText load FAILED (ui_text)");
    }
    for (int i = 0; i < 13; ++i) slots[i].exists = false;

    if (!audio.init()) {
        logBootStep("audio.init FAILED (no NDSP/CSND)");
    } else {
        char amsg[64];
        snprintf(amsg, sizeof(amsg), "audio.init ok backend=%s sfx_slots=%d",
                 audio.backendName(), audio.sfxSlotCount());
        logBootStep(amsg);
    }
    ui.audio_unavailable = !audio.isAudioAvailable();
    g_audio_ptr = &audio;
    aptHook(&g_apt_cookie, aptHookCallback, nullptr);

    if (!renderer.init(&ui_text, hw)) {
        logBootStep("renderer.init FAILED");
    } else {
        logBootStep("renderer.init ok");
    }

    bool vm_ok = vm.init("romfs:", &audio, &renderer);
    logBootStep(vm_ok ? "vm.init ok" : "vm.init FAILED");

    auto& st = vm.state();
    st.video_player = &video_player;
    st.music_vol = audio.getMusicVolume();
    st.sound_vol = audio.getSoundVolume();
    st.audio_backend_name = audio.backendName();
    st.audio_is_csnd = (audio.backendKind() == zato::AudioBackendKind::Csnd);
    st.audio_underruns = audio.getUnderrunCount();
    renderer.applyConfig(st);
    ui.has_save = vm.hasAnySave();
    for (int i = 0; i < 13; ++i) slots[i] = vm.slotInfo(i);

    auto startIntroOrTitle = [&]() {
        if (video_player.open("romfs:/vid/intro.zvid", "romfs:/snd/intro_vid.wav", &audio, hw.videoHalfIdct())) {
            ui.mode = zato::AppMode::Movie;
            logBootStep("intro video open ok");
        } else {
            ui.mode = zato::AppMode::Title;
            logBootStep("intro video open FAILED -> Title");
        }
    };

    renderer.clearBootBuffers();
    if (!vm.hasSettingsFile()) {
        ui.mode = zato::AppMode::FirstLangSetup;
        ui.first_lang_cursor = 1; // default highlight: Bilingual
        logBootStep("first run -> FirstLangSetup");
    } else {
        startIntroOrTitle();
    }

    float frame_hist[120] = {0};
    int   frame_hist_n = 0;
    int   frame_hist_idx = 0;

    u64 last_tick = svcGetSystemTick();
    uint32_t frame_counter = 0;

    // CirclePad -> D-Pad: first-frame edge, 0.30s initial delay, 0.10s repeat.
    u32   pad_dir = 0;
    float pad_repeat = 0.0f;
    // Long-hold RIGHT fast-forward (does not collide with L/R/X/Y/ZL/ZR).
    float skip_hold = 0.0f;
    float skip_step = 0.0f;
    bool  skip_active = false;
    // Audit log de-throttle (30s or visible state change).
    int         log_mode = -1;
    int         log_lang = -1;
    std::string log_chapter;
    std::string log_bgm;
    float       log_mv = -1.0f;
    float       log_sv = -1.0f;
    float       log_auto = -1.0f;
    zato::AppMode prev_mode = ui.mode;
    zato::TitleOverlay prev_title_overlay = ui.title_overlay;
    bool prev_menu = false;
    bool prev_backlog = false;

    while (aptMainLoop() && !g_request_exit) {
        u64 now_tick = svcGetSystemTick();
        float dt = static_cast<float>(now_tick - last_tick) / static_cast<float>(SYSCLOCK_ARM11);
        if (dt <= 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;
        if (frame_counter < 2) dt = 1.0f / 60.0f;  // T05: steady first 2 frames.
        last_tick = now_tick;

        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();

        // CirclePad emulates the D-Pad: edge-triggered, then 0.30s delay / 0.10s repeat.
        circlePosition cp;
        hidCircleRead(&cp);
        u32 pad_now = 0;
        if (cp.dx >  0x30) pad_now |= KEY_DRIGHT;
        if (cp.dx < -0x30) pad_now |= KEY_DLEFT;
        if (cp.dy >  0x30) pad_now |= KEY_DDOWN;
        if (cp.dy < -0x30) pad_now |= KEY_DUP;
        if (pad_now != pad_dir) {
            pad_dir = pad_now;
            if (pad_now) {
                kDown |= pad_now;
                pad_repeat = 0.30f;
            }
        } else if (pad_now) {
            pad_repeat -= dt;
            if (pad_repeat <= 0.0f) {
                kDown |= pad_now;
                pad_repeat = 0.10f;
            }
        }
        st.fps = 0.9f * st.fps + 0.1f * (1.0f / dt);
        st.frame_ms = dt * 1000.0f;
        st.audio_underruns = audio.getUnderrunCount();
        frame_hist[frame_hist_idx] = st.frame_ms;
        frame_hist_idx = (frame_hist_idx + 1) % 120;
        if (frame_hist_n < 120) ++frame_hist_n;
        if ((frame_counter % 30) == 0 && frame_hist_n > 0) {
            float sorted[120];
            memcpy(sorted, frame_hist, static_cast<size_t>(frame_hist_n) * sizeof(float));
            std::sort(sorted, sorted + frame_hist_n);
            st.frame_p50_ms = sorted[(frame_hist_n * 50) / 100];
            st.frame_p95_ms = sorted[std::min(frame_hist_n - 1, (frame_hist_n * 95) / 100)];
            st.frame_p99_ms = sorted[std::min(frame_hist_n - 1, (frame_hist_n * 99) / 100)];
        }
        st.peek_zh_held = (!st.show_menu && ui.mode == zato::AppMode::Game &&
                           (kHeld & KEY_R) != 0);

        // Start + Select cleanly exits to Home / HBL.
        if ((kHeld & KEY_START) && (kDown & KEY_SELECT)) break;

        // Touch actions (renderer registers regions while drawing the frame).
        uint32_t touch_act = zato::TA_NONE;
        uint16_t touch_x = 0, touch_y = 0;
        if (kDown & KEY_TOUCH) {
            touchPosition tp;
            hidTouchRead(&tp);
            touch_x = tp.px;
            touch_y = tp.py;
            touch_act = renderer.hitTest(tp.px, tp.py);
        }

        switch (ui.mode) {
        case zato::AppMode::Splash: {
            ui.splash_t += dt;
            if (ui.splash_t < 0.8f)       ui.splash_stage = 0;
            else if (ui.splash_t < 1.6f)  ui.splash_stage = 1;
            else                          ui.splash_stage = 2;
            if (ui.splash_t >= 2.6f || (kDown & (KEY_A | KEY_B | KEY_START | KEY_TOUCH))) {
                ui.mode = zato::AppMode::Title;
                ui.has_save = vm.hasAnySave();
                st.toast_timer = 0.0f;
            }
            break;
        }

        case zato::AppMode::FirstLangSetup: {
            if (kDown & KEY_DUP)   ui.first_lang_cursor = (ui.first_lang_cursor + 2) % 3;
            if (kDown & KEY_DDOWN) ui.first_lang_cursor = (ui.first_lang_cursor + 1) % 3;
            if (touch_act >= zato::TA_FIRST_LANG0 && touch_act <= zato::TA_FIRST_LANG2) {
                ui.first_lang_cursor = static_cast<int>(touch_act - zato::TA_FIRST_LANG0);
                kDown |= KEY_A;
            }
            if (kDown & (KEY_A | KEY_START)) {
                st.lang_mode = static_cast<zato::LangMode>(std::clamp(ui.first_lang_cursor, 0, 2));
                vm.saveSettings();
                startIntroOrTitle();
            }
            break;
        }

        case zato::AppMode::Title: {
            if (ui.title_overlay == zato::TitleOverlay::Diagnostics) {
                if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                    ui.title_overlay = zato::TitleOverlay::Settings;
                }
                break;
            }
            if (ui.title_overlay == zato::TitleOverlay::Settings) {
                const int n = zato::Renderer::kSettingsItemCount;
                if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                    ui.title_overlay = zato::TitleOverlay::None;
                } else if (touch_act >= zato::TA_ROW0) {
                    int srow = static_cast<int>(
                        (static_cast<float>(touch_y) - zato::Renderer::kSettingsStartY) /
                        zato::Renderer::kSettingsRowH);
                    if (srow >= 0 && srow < n) {
                        st.menu_cursor = srow;
                        if (srow == n - 1) {
                            ui.title_overlay = zato::TitleOverlay::Diagnostics;
                        } else {
                            int dir = (touch_x < 148.0f) ? -1 : 1;
                            applySettingsCursor(st, audio, renderer, vm, dir);
                        }
                    }
                } else {
                    if (kDown & KEY_DUP)   st.menu_cursor = (st.menu_cursor + n - 1) % n;
                    if (kDown & KEY_DDOWN) st.menu_cursor = (st.menu_cursor + 1) % n;
                    if (st.menu_cursor == n - 1 && (kDown & KEY_A)) {
                        ui.title_overlay = zato::TitleOverlay::Diagnostics;
                    } else {
                        int dir = ((kDown & KEY_DRIGHT) || (kDown & KEY_A)) ? 1
                                  : ((kDown & KEY_DLEFT) ? -1 : 0);
                        if (dir != 0) applySettingsCursor(st, audio, renderer, vm, dir);
                    }
                }
                break;
            }
            if (ui.title_overlay == zato::TitleOverlay::Load) {
                if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                    ui.title_overlay = zato::TitleOverlay::None;
                } else {
                    if (kDown & KEY_DUP)   st.menu_cursor = (st.menu_cursor + 11) % 12;
                    if (kDown & KEY_DDOWN) st.menu_cursor = (st.menu_cursor + 1) % 12;
                    if (touch_act >= zato::TA_ROW0) {
                        int page = (st.menu_cursor / 6) * 6;
                        int row = static_cast<int>(touch_act - zato::TA_ROW0);
                        if (row >= 0 && row < 6 && (page + row) < 12) {
                            st.menu_cursor = page + row;
                            kDown |= KEY_A;
                        }
                    }
                    if (kDown & KEY_A) {
                        int slot = st.menu_cursor + 1;
                        if (vm.loadSlot(slot)) {
                            ui.title_overlay = zato::TitleOverlay::None;
                            st.show_menu = false;
                            st.show_backlog = false;
                            vm.showToast(ui_text.get(UI_TOAST_LOADED, st.lang_mode));
                            ui.mode = zato::AppMode::Game;
                        } else {
                            vm.showToast(ui_text.get(UI_TOAST_EMPTY, st.lang_mode));
                        }
                    }
                }
                break;
            }

            const int kTitleItems = zato::Renderer::kTitleItemCount;  // 7
            if (kDown & KEY_DUP)    ui.title_cursor = (ui.title_cursor + kTitleItems - 1) % kTitleItems;
            if (kDown & KEY_DDOWN)  ui.title_cursor = (ui.title_cursor + 1) % kTitleItems;
            if (touch_act >= zato::TA_TITLE0 && touch_act <= zato::TA_TITLE6) {
                ui.title_cursor = static_cast<int>(touch_act - zato::TA_TITLE0);
                kDown |= KEY_A;
            }
            if (kDown & KEY_A) {
                st.peek_zh_toggled = false;
                switch (ui.title_cursor) {
                case 0: // New game
                    vm.restart();
                    ui.mode = zato::AppMode::Game;
                    break;
                case 1: // Continue: newest valid slot by timestamp, else fresh start
                    vm.refreshSlotStatus();
                    for (int i = 0; i < 13; ++i) slots[i] = vm.slotInfo(i);
                    {
                        int best = -1;
                        uint64_t best_ts = 0;
                        for (int i = 0; i < 13; ++i) {
                            if (slots[i].exists && slots[i].timestamp >= best_ts) {
                                best_ts = slots[i].timestamp;
                                best = i;
                            }
                        }
                        if (best >= 0 && vm.loadSlot(best)) {
                            ui.mode = zato::AppMode::Game;
                        } else {
                            vm.restart();
                            ui.mode = zato::AppMode::Game;
                        }
                    }
                    break;
                case 2: // Load -> stay in Title with TitleLoadOverlay (never leak into Game)
                    vm.refreshSlotStatus();
                    for (int i = 0; i < 13; ++i) slots[i] = vm.slotInfo(i);
                    st.menu_cursor = 0;
                    ui.title_overlay = zato::TitleOverlay::Load;
                    break;
                case 3: // Gallery
                    ui.gallery_cursor = 0;
                    ui.gallery_scroll = 0;
                    ui.mode = zato::AppMode::Gallery;
                    syncGallerySelection(ui, vm);
                    break;
                case 4: // Settings -> stay in Title with TitleSettingsOverlay (never leak into Game)
                    st.menu_cursor = 0;
                    ui.title_overlay = zato::TitleOverlay::Settings;
                    break;
                case 5: // Credits
                    ui.credits_page = 0;
                    ui.mode = zato::AppMode::Credits;
                    break;
                case 6: // Exit game -> back to HOME menu
                    g_request_exit = true;
                    break;
                }
            }
            break;
        }

        case zato::AppMode::Gallery: {
            int n = vm.galleryCount();
            if (n > 0) {
                if (kDown & (KEY_DLEFT | KEY_DUP | KEY_L))   ui.gallery_cursor = (ui.gallery_cursor + n - 1) % n;
                if (kDown & (KEY_DRIGHT | KEY_DDOWN | KEY_R)) ui.gallery_cursor = (ui.gallery_cursor + 1) % n;
                if (touch_act == zato::TA_GALLERY_PREV) ui.gallery_cursor = (ui.gallery_cursor + n - 1) % n;
                if (touch_act == zato::TA_GALLERY_NEXT) ui.gallery_cursor = (ui.gallery_cursor + 1) % n;
                if (touch_act >= zato::TA_ROW0) {
                    int cell = static_cast<int>(touch_act - zato::TA_ROW0);
                    int idx = ui.gallery_scroll + cell;
                    if (cell < 9 && idx >= 0 && idx < n) ui.gallery_cursor = idx;
                }
                if ((touch_act == zato::TA_GALLERY_OPEN) || (kDown & KEY_A)) {
                    vm.markSeen(vm.galleryTexAt(ui.gallery_cursor));
                    vm.saveProgress();
                }
            }
            // Keep scroll, selection and the top-screen preview locked together.
            syncGallerySelection(ui, vm);
            if ((kDown & KEY_B) || touch_act == zato::TA_GALLERY_BACK) {
                ui.mode = zato::AppMode::Title;
                ui.has_save = vm.hasAnySave();
            }
            break;
        }

        case zato::AppMode::Credits: {
            if (kDown & (KEY_A | KEY_DRIGHT | KEY_DDOWN) || touch_act == zato::TA_CREDITS_NEXT) {
                ui.credits_page++;
            }
            if (kDown & KEY_B || touch_act == zato::TA_CREDITS_BACK) {
                ui.mode = zato::AppMode::Title;
                ui.has_save = vm.hasAnySave();
            }
            break;
        }

        case zato::AppMode::Movie: {
            if (video_player.isPlaying()) {
                // T05: original intro OP video.
                video_player.update();
                bool skip = (kDown & (KEY_A | KEY_B | KEY_START | KEY_SELECT)) ||
                            touch_act == zato::TA_MOVIE_SKIP || (kDown & KEY_TOUCH);
                if (skip || !video_player.isPlaying()) {
                    video_player.close();
                    ui.mode = zato::AppMode::Title;
                    ui.has_save = vm.hasAnySave();
                    st.peek_zh_toggled = false;
                }
                break;
            }
            // OP_MOVIE cutscene wait: no video asset, so consume it safely.
            if (kDown & (KEY_B | KEY_A | KEY_START) || touch_act == zato::TA_MOVIE_SKIP) {
                vm.clearPendingMovie();
                vm.advance();
                if (vm.hasEnded()) {
                    ui.credits_page = 0;
                    ui.mode = zato::AppMode::Credits;
                } else {
                    ui.mode = zato::AppMode::Game;
                }
            }
            break;
        }

        case zato::AppMode::Game:
        default: {
            if (st.show_menu) {
                if (ui.show_diagnostics) {
                    if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                        ui.show_diagnostics = false;
                    }
                    break;
                }
                // ---- System menu ----
                if (touch_act >= zato::TA_TAB0 && touch_act <= zato::TA_TAB4) {
                    st.menu_tab = static_cast<zato::MenuTab>(touch_act - zato::TA_TAB0);
                    st.menu_cursor = 0;
                }
                if (kDown & KEY_L) {
                    st.menu_tab = static_cast<zato::MenuTab>((static_cast<int>(st.menu_tab) + 4) % 5);
                    st.menu_cursor = 0;
                }
                if (kDown & KEY_R) {
                    st.menu_tab = static_cast<zato::MenuTab>((static_cast<int>(st.menu_tab) + 1) % 5);
                    st.menu_cursor = 0;
                }
                if (touch_act == zato::TA_MENU_UP)   kDown |= KEY_DUP;
                if (touch_act == zato::TA_MENU_DOWN) kDown |= KEY_DDOWN;
                if (touch_act == zato::TA_MENU_OK)   kDown |= KEY_A;
                if (touch_act == zato::TA_MENU_RESUME) {
                    st.show_menu = false;
                } else if (touch_act == zato::TA_MENU_TITLE) {
                    vm.saveProgress();
                    st.show_menu = false;
                    st.peek_zh_toggled = false;
                    audio.stopMusic();
                    ui.mode = zato::AppMode::Title;
                    ui.has_save = vm.hasAnySave();
                } else if (touch_act == zato::TA_MENU_EXIT) {
                    vm.saveProgress();
                    g_request_exit = true;
                } else if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                    st.show_menu = false;
                } else if (touch_act >= zato::TA_ROW0) {
                    int row = static_cast<int>(touch_act - zato::TA_ROW0);
                    if (st.menu_tab == zato::MenuTab::SAVE || st.menu_tab == zato::MenuTab::LOAD) {
                        if (row >= 0 && row <= 12) {
                            st.menu_cursor = row;
                            kDown |= KEY_A;
                        }
                    } else if (st.menu_tab == zato::MenuTab::CHAPTERS) {
                        int n = static_cast<int>(vm.chapterNames().size());
                        if (row >= 0 && row < n) {
                            st.menu_cursor = row;
                            kDown |= KEY_A;
                        }
                    } else if (st.menu_tab == zato::MenuTab::SETTINGS) {
                        int srow = static_cast<int>(
                            (static_cast<float>(touch_y) - zato::Renderer::kSettingsStartY) /
                            zato::Renderer::kSettingsRowH);
                        const int n = zato::Renderer::kSettingsItemCount;
                        if (srow >= 0 && srow < n) {
                            st.menu_cursor = srow;
                            if (srow == n - 1) {
                                ui.show_diagnostics = true;
                            } else {
                                int dir = (touch_x < 148.0f) ? -1 : 1;
                                applySettingsCursor(st, audio, renderer, vm, dir);
                            }
                        }
                    }
                } else if (st.menu_tab == zato::MenuTab::SAVE ||
                           st.menu_tab == zato::MenuTab::LOAD) {
                    if (kDown & KEY_DUP)   st.menu_cursor = (st.menu_cursor + 11) % 12;
                    if (kDown & KEY_DDOWN) st.menu_cursor = (st.menu_cursor + 1) % 12;
                    if (kDown & KEY_A) {
                        int slot = st.menu_cursor + 1;
                        if (st.menu_tab == zato::MenuTab::SAVE) {
                            if (vm.saveSlot(slot)) {
                                slots[slot] = vm.slotInfo(slot);
                                st.slot_exists[slot] = true;
                                vm.showToast(ui_text.get(UI_TOAST_SAVED, st.lang_mode));
                            }
                        } else if (vm.loadSlot(slot)) {
                            vm.showToast(ui_text.get(UI_TOAST_LOADED, st.lang_mode));
                            st.show_menu = false;
                        } else {
                            vm.showToast(ui_text.get(UI_TOAST_EMPTY, st.lang_mode));
                        }
                    }
                } else if (st.menu_tab == zato::MenuTab::CHAPTERS) {
                    int n = static_cast<int>(vm.chapterNames().size());
                    if (n > 0) {
                        if (kDown & KEY_DUP)   st.menu_cursor = (st.menu_cursor + n - 1) % n;
                        if (kDown & KEY_DDOWN) st.menu_cursor = (st.menu_cursor + 1) % n;
                        if (kDown & KEY_A) {
                            vm.jumpToChapter(static_cast<uint32_t>(st.menu_cursor));
                            vm.showToast(ui_text.get(UI_TOAST_CHAPTER, st.lang_mode));
                            st.show_menu = false;
                        }
                    }
                } else if (st.menu_tab == zato::MenuTab::GALLERY) {
                    int n = vm.galleryCount();
                    if (n > 0) {
                        if (kDown & KEY_DLEFT)  st.gallery_index = (st.gallery_index + n - 1) % n;
                        if (kDown & KEY_DRIGHT) st.gallery_index = (st.gallery_index + 1) % n;
                        st.gallery_tex_id = vm.galleryTexAt(st.gallery_index);
                    }
                } else if (st.menu_tab == zato::MenuTab::SETTINGS) {
                    const int n = zato::Renderer::kSettingsItemCount;
                    if (kDown & KEY_DUP)   st.menu_cursor = (st.menu_cursor + n - 1) % n;
                    if (kDown & KEY_DDOWN) st.menu_cursor = (st.menu_cursor + 1) % n;
                    if (st.menu_cursor == n - 1 && (kDown & KEY_A)) {
                        ui.show_diagnostics = true;
                    } else {
                        int dir = ((kDown & KEY_DRIGHT) || (kDown & KEY_A)) ? 1
                                  : ((kDown & KEY_DLEFT) ? -1 : 0);
                        if (dir != 0) applySettingsCursor(st, audio, renderer, vm, dir);
                    }
                }
            } else {
                // ---- Story gameplay ----
                if (touch_act == zato::TA_NEXT && !st.show_backlog &&
                    st.subtitle_dock == zato::SubtitleDock::BOTTOM_SCREEN) {
                    if (!vm.state().reveal_done) vm.finishReveal();
                    else                         vm.advance();
                    touch_act = zato::TA_NONE;  // consume once: no same-frame double advance
                }
                if ((kDown & KEY_START) && st.hard_pause_skip_hint && !st.show_backlog) {
                    vm.advance();
                } else if ((kDown & KEY_START) || touch_act == zato::TA_MENU) {
                    vm.refreshSlotStatus();
                    for (int i = 0; i < 13; ++i) slots[i] = vm.slotInfo(i);
                    st.show_menu = true;
                    st.show_backlog = false;
                    st.menu_cursor = 0;
                }
                if ((kDown & KEY_L) || touch_act == zato::TA_LANG) {
                    cycleLanguage(st, ui_text, vm, 1);
                }
                if ((kDown & KEY_SELECT) || touch_act == zato::TA_DOCK) {
                    toggleDock(st, ui_text, vm);
                }
                if (touch_act == zato::TA_PEEK) {
                    st.peek_zh_toggled = !st.peek_zh_toggled;  // T05: tap-to-peek toggle
                }
                if ((kDown & KEY_ZL) || touch_act == zato::TA_QSAVE) {
                    if (vm.saveSlot(0)) {
                        slots[0] = vm.slotInfo(0);
                        st.slot_exists[0] = true;
                        vm.showToast(ui_text.get(UI_TOAST_SAVED, st.lang_mode));
                    }
                }
                if ((kDown & KEY_ZR) || touch_act == zato::TA_QLOAD) {
                    if (vm.loadSlot(0)) vm.showToast(ui_text.get(UI_TOAST_LOADED, st.lang_mode));
                    else                vm.showToast(ui_text.get(UI_TOAST_NO_SAVE, st.lang_mode));
                }
                if ((kDown & KEY_Y) || touch_act == zato::TA_AUTO) {
                    st.auto_play = !st.auto_play;
                    vm.showToast(ui_text.get(st.auto_play ? UI_TOAST_AUTO_ON : UI_TOAST_AUTO_OFF,
                                             st.lang_mode));
                }
                if ((kDown & KEY_X) || touch_act == zato::TA_LOG) {
                    st.show_backlog = !st.show_backlog;
                    st.backlog_scroll = 0;
                }
                const int max_scroll = std::max(0, static_cast<int>(vm.backlog().size()) - 1);
                if (touch_act == zato::TA_BACKLOG_UP && st.backlog_scroll < max_scroll)   st.backlog_scroll++;
                if (touch_act == zato::TA_BACKLOG_DOWN && st.backlog_scroll > 0) st.backlog_scroll--;
                if (touch_act == zato::TA_BACKLOG_CLOSE) st.show_backlog = false;
                if ((kDown & KEY_B) || touch_act == zato::TA_HIDE) {
                    if (st.show_backlog) st.show_backlog = false;
                    else                st.hide_ui = !st.hide_ui;
                }
                if (st.show_backlog) {
                    if ((kDown & KEY_DUP) && st.backlog_scroll < max_scroll)   st.backlog_scroll++;
                    if ((kDown & KEY_DDOWN) && st.backlog_scroll > 0) st.backlog_scroll--;
                } else if ((kDown & KEY_A) || touch_act == zato::TA_NEXT) {
                    if (st.hide_ui) st.hide_ui = false;
                    else if (!vm.state().reveal_done) vm.finishReveal();
                    else                             vm.advance();
                }

                // Long-hold RIGHT: fast-forward (L/R/X/Y/ZL/ZR bindings untouched).
                if (!st.show_backlog && (kHeld & KEY_DRIGHT)) {
                    skip_hold += dt;
                    if (skip_hold >= 0.35f) {
                        if (!skip_active) {
                            skip_active = true;
                            st.fast_skip = true;
                            vm.showToast(ui_text.get(UI_TOAST_SKIP, st.lang_mode));
                        }
                        vm.skipTransition();
                        vm.finishReveal();
                        skip_step -= dt;
                        if (skip_step <= 0.0f) {
                            skip_step = 0.04f;
                            vm.advance();
                        }
                    }
                } else {
                    skip_hold = 0.0f;
                    skip_step = 0.0f;
                    skip_active = false;
                    st.fast_skip = false;
                }

                // OP_MOVIE: no bundled movie asset; consume the wait and keep going.
                if (vm.pendingMovieId() != zato::kNoTex) {
                    vm.clearPendingMovie();
                    vm.advance();
                }

                // Credits only when the VM explicitly reached END_GAME / end of script.
                if (vm.hasEnded() && !st.show_menu) {
                    ui.credits_page = 0;
                    ui.mode = zato::AppMode::Credits;
                }
            }
            break;
        }
        }

        // B-04: strictly gate vm.update(dt) to active gameplay (never run in Splash/Movie/Title/menus).
        if (ui.mode == zato::AppMode::Game && !st.show_menu && !st.show_backlog) {
            vm.update(dt);
        }
        audio.update();
        renderer.updateParticles(dt, st.snow_mask);

        // A mode/menu/overlay switch invalidates the previous frame's touch regions.
        if (ui.mode != prev_mode || ui.title_overlay != prev_title_overlay ||
            st.show_menu != prev_menu || st.show_backlog != prev_backlog) {
            renderer.clearTouchRegions();
            prev_mode = ui.mode;
            prev_title_overlay = ui.title_overlay;
            prev_menu = st.show_menu;
            prev_backlog = st.show_backlog;
            skip_hold = 0.0f;
            skip_step = 0.0f;
            skip_active = false;
            st.fast_skip = false;
        }

        renderer.renderFrame(st, ui, vm.backlog(), vm.chapterNames(), slots, &vm.gallery());

        // Audit log: 30s heartbeat or visible state change (SD-card friendly).
        bool log_changed = static_cast<int>(ui.mode) != log_mode || st.current_chapter != log_chapter ||
                           st.current_bgm_name != log_bgm ||
                           static_cast<int>(st.lang_mode) != log_lang ||
                           st.music_vol != log_mv || st.sound_vol != log_sv ||
                           st.auto_delay != log_auto;
        if (++frame_counter % 1800 == 0 || log_changed) {
            writeAuditLog(st, ui, audio, renderer);
            log_mode = static_cast<int>(ui.mode);
            log_lang = static_cast<int>(st.lang_mode);
            log_chapter = st.current_chapter;
            log_bgm = st.current_bgm_name;
            log_mv = st.music_vol;
            log_sv = st.sound_vol;
            log_auto = st.auto_delay;
        }
    }

    writeAuditLog(st, ui, audio, renderer);
    g_video_ptr = nullptr;
    aptUnhook(&g_apt_cookie);
    if (ui.mode == zato::AppMode::Game) vm.saveProgress();  // never clobber saves from Title
    video_player.close();
    vm.shutdown();
    renderer.shutdown();
    audio.shutdown();
    romfsExit();
    return 0;
}
