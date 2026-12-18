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
#include <malloc.h>

using namespace zato;

namespace {

zato::AudioEngine* g_audio_ptr = nullptr;
zato::VideoPlayer* g_video_ptr = nullptr;
aptHookCookie g_apt_cookie;
bool resumed = false;
bool music_paused = false;
unsigned suspend_mask = 0;
bool g_request_exit = false;  // T05: safe exit back to the HOME menu.

// ---- boot / diagnostic logging (sdmc:/3ds/zato-3ds/audit_log.txt) ----------
void moveSetting(RenderState& st, u32 keys, uint32_t touch) {
    const int n = Renderer::kSettingsItemCount;
    if (touch == TA_PREV_PAGE || touch == TA_NEXT_PAGE || (keys & KEY_SELECT)) {
        st.menu_cursor = st.menu_cursor < Renderer::kSettingsVisibleRows ? Renderer::kSettingsVisibleRows : 0;
    } else if (keys & (KEY_DUP | KEY_DDOWN)) {
        const int step = keys & KEY_DUP ? n - 1 : 1;
        do {
            st.menu_cursor = (st.menu_cursor + step) % n;
        } while (!Renderer::settingEnabled(st.cinema, st.menu_cursor));
    }
}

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
    fprintf(f, "[resources] ms=%llu heap_reusable=%d linear_free=%lu media_files=%d media_threads=%d page=%u seq=%lu menu=%d\n",
            (unsigned long long)osGetTime(), int(mallinfo().fordblks), (unsigned long)linearSpaceFree(),
            int(audio.musicFileOpen()) + (g_video_ptr ? g_video_ptr->openFiles() : 0),
            int(audio.streamThreadActive()) + int(g_video_ptr && g_video_ptr->workerActive()),
            unsigned(st.page), (unsigned long)st.say_seq, int(st.show_menu));
    fprintf(f,
            "[ZATO-3DS] mode=%d chapter=%s bgm=%s fps=%.1f frame_ms=%.2f "
            "p50=%.2f p95=%.2f p99=%.2f tex_hit=%.1f%% tex_mb=%.2f "
            "lang=%d backend=%s audio_underruns=%lu music_vol=%.2f sound_vol=%.2f\n",
            static_cast<int>(ui.mode), st.current_chapter.c_str(),
            st.tape.c_str(), st.fps, st.frame_ms,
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
        unsigned previous = suspend_mask;
        suspend_mask |= hook == APTHOOK_ONSLEEP ? 1u : 2u;
        if (previous) return;
        if (g_audio_ptr) g_audio_ptr->onSuspend();
        if (g_video_ptr) g_video_ptr->onSuspend();
    } else if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) {
        if (!suspend_mask) return;
        suspend_mask &= ~(hook == APTHOOK_ONWAKEUP ? 1u : 2u);
        if (suspend_mask) return;
        resumed = true;
        if (g_audio_ptr && !music_paused) g_audio_ptr->onResume();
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
        st.selectPanel(dir);
        if (!dir) return;
        st.immersive = false;
    } else if (st.menu_cursor == 3) {
        st.font_size = (st.font_size == 0) ? 1 : 0;
    } else if (st.menu_cursor == 4) {
        st.text_speed = static_cast<uint8_t>((st.text_speed + 4 + dir) % 4);
    } else if (st.menu_cursor == 5) {
        st.depth_level = static_cast<uint8_t>((st.depth_level + 3 + dir) % 3);
        st.stereo_depth = (st.depth_level == 0) ? 0.6f : (st.depth_level == 2 ? 1.35f : 1.0f);
    } else if (st.menu_cursor == 6) {
        st.screen_mode = (st.screen_mode + (dir < 0 ? 2 : 1)) % 3;
        renderer.applyConfig(st);
    } else if (st.menu_cursor == 7) {
        audio.setMusicVolume(audio.getMusicVolume() + dir * 0.1f);
        st.music_vol = audio.getMusicVolume();
    } else if (st.menu_cursor == 8) {
        audio.setSoundVolume(audio.getSoundVolume() + dir * 0.1f);
        st.sound_vol = audio.getSoundVolume();
    } else if (st.menu_cursor == 9) {
        constexpr float kAutoMin = 0.2f, kAutoMax = 5.0f;
        st.auto_delay = std::clamp(st.auto_delay + dir * 0.1f, kAutoMin, kAutoMax);
    } else if (st.menu_cursor == 10) st.cinema = !st.cinema;
    else if (!Renderer::settingEnabled(st.cinema, st.menu_cursor)) return;
    else if (st.menu_cursor == 11) st.keyclick = !st.keyclick;
    else if (st.menu_cursor == 12) st.vignette = !st.vignette;
    else if (st.menu_cursor == 13) st.focus = !st.focus;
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
    zato::SlotInfo     slots[zato::ScriptVM::kAuto + 1];
    zato::VideoPlayer  video_player;
    g_video_ptr = &video_player;

    const bool ui_ok = ui_text.load("romfs:");
    if (!ui_ok) {
        logBootStep("UiText load FAILED (ui_text)");
    }
    for (int i = 0; i <= zato::ScriptVM::kAuto; ++i) slots[i].exists = false;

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

    const bool render_ok = renderer.init(&ui_text, hw);
    if (!render_ok) {
        logBootStep("renderer.init FAILED");
    } else {
        logBootStep("renderer.init ok");
    }

    bool vm_ok = render_ok && ui_ok && vm.init("romfs:", &audio, &renderer);
    logBootStep(vm_ok ? "vm.init ok" : "vm.init FAILED");

    if (!vm_ok) {
        aptUnhook(&g_apt_cookie);
        audio.shutdown();
        renderer.shutdown();
        gfxInitDefault();
        consoleInit(GFX_BOTTOM, nullptr);
        printf("Z.A.T.O. / Startup failed\n\n%s\n\nReinstall the package.\nSTART  Exit\n",
               R_FAILED(rc) ? "Cannot mount RomFS" : !render_ok ? "Missing or invalid font / atlas" :
               !ui_ok ? "Missing UI strings" : "Invalid script or string table");
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) break;
            gspWaitForVBlank();
        }
        gfxExit();
        if (R_SUCCEEDED(rc)) romfsExit();
        return 1;
    }
    auto& st = vm.state();
    st.video_player = &video_player;
    st.music_vol = audio.getMusicVolume();
    st.sound_vol = audio.getSoundVolume();
    st.audio_backend_name = audio.backendName();
    st.audio_is_csnd = (audio.backendKind() == zato::AudioBackendKind::Csnd);
    st.audio_underruns = audio.getUnderrunCount();
    renderer.applyConfig(st);
    ui.has_save = vm.hasAnySave();
    for (int i = 0; i <= zato::ScriptVM::kAuto; ++i) slots[i] = vm.slotInfo(i);

    zato::AppMode movie_return_mode = zato::AppMode::Title;
    uint32_t movie_return_bgm = zato::kNoTex;
    auto startIntroOrTitle = [&](zato::AppMode ret_mode = zato::AppMode::Title) {
        movie_return_mode = ret_mode;
        movie_return_bgm = (ret_mode == zato::AppMode::Game) ? audio.currentMusic() : zato::kNoTex;
        if (video_player.open("romfs:/vid/intro.zvid", "romfs:/snd/intro_vid.wav", &audio, hw.videoHalfIdct())) {
            ui.mode = zato::AppMode::Movie;
            logBootStep("intro video open ok");
        } else {
            ui.mode = ret_mode;
            logBootStep("intro video open FAILED -> fallback");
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

    const auto button = vm.findAudioBySubstring("/button_mp3");
    const auto confirm = vm.findAudioBySubstring("/pop_mp3");
    const auto key = vm.findAudioBySubstring("/kb_mp3");
    uint32_t prev_seq = 0;
    size_t prev_chars = 0;
    u64 prev_click = 0;
    u64 last_tick = svcGetSystemTick();
    uint32_t frame_counter = 0;

    // CirclePad -> D-Pad: first-frame edge, 0.30s initial delay, 0.10s repeat.
    u32   pad_dir = 0;
    float pad_repeat = 0.0f;
    // Long-hold RIGHT fast-forward & LEFT rollback (dialogue-box gated).
    float skip_hold = 0.0f;
    float skip_step = 0.0f;
    bool  skip_active = false;
    float back_hold = 0.0f;
    float back_step = 0.0f;
    // Audit heartbeat and UI transitions.
    int   log_mode = -1;
    zato::AppMode prev_mode = ui.mode;
    zato::TitleOverlay prev_title_overlay = ui.title_overlay;
    bool prev_menu = false;
    bool prev_backlog = false;

    std::vector<uint32_t> library;
    uint32_t title_music = kNoTex;
    auto pauseLibrary = [&](bool pause) {
        music_paused = st.listening_paused = pause;
        if (pause) audio.onSuspend();
        else if (!suspend_mask) audio.onResume();
    };
    auto playSelection = [&]() {
        pauseLibrary(false);
        audio.stopMusic(0);
        uint32_t id = library[st.track_index];
        st.selection = audio.trackName(id);
        if (!audio.playMusic(id, 0, st.repeat_track)) st.selection = "Playback unavailable";
    };
    u64 last_sample = 0;
    u64 preview_closed = 0;
    uint32_t pressed = TA_NONE;
    bool block_navigation = false;
    while (aptMainLoop() && !g_request_exit) {
        u64 now_tick = svcGetSystemTick();
        float dt = static_cast<float>(now_tick - last_tick) / static_cast<float>(SYSCLOCK_ARM11);
        if (dt <= 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;
        if (frame_counter < 2) dt = 1.0f / 60.0f;  // T05: steady first 2 frames.
        last_tick = now_tick;

        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();
        const bool toggle_focus = !resumed && (kDown & KEY_DDOWN);

        // CirclePad emulates the D-Pad: capture raw edge/held for gameplay, and
        // inject 0.30s/0.10s repeat into kDown only for menus / non-story screens.
        circlePosition cp;
        hidCircleRead(&cp);
        u32 pad_now = 0;
        const bool woke = resumed;
        if (resumed) {
            resumed = false;
            dt = 1.f / 60;
            kDown = 0;
            block_navigation = true;
            pressed = TA_NONE;
            skip_active = st.fast_skip = false;
            skip_hold = skip_step = back_hold = back_step = 0;
        }
        if (block_navigation) {
            const u32 directions = KEY_DRIGHT | KEY_DLEFT;
            block_navigation = (kHeld & directions) || std::abs(int(cp.dx)) > 0x30;
            kDown &= ~directions;
            kHeld &= ~directions;
            cp.dx = 0;
        }
        if (cp.dx >  0x30) pad_now |= KEY_DRIGHT;
        if (cp.dx < -0x30) pad_now |= KEY_DLEFT;
        if (cp.dy >  0x30) pad_now |= KEY_DUP;
        if (cp.dy < -0x30) pad_now |= KEY_DDOWN;
        if (ui.mode == zato::AppMode::Gallery && ui.zoom > 1) {
            const float mx = 208*ui.zoom - 204, my = 120*(ui.zoom-1);
            if (pad_now & (KEY_DLEFT | KEY_DRIGHT))
                ui.pan_x = std::clamp(ui.pan_x - cp.dx*dt, -mx, mx);
            if (pad_now & (KEY_DUP | KEY_DDOWN))
                ui.pan_y = std::clamp(ui.pan_y + cp.dy*dt, -my, my);
            pad_now = 0;
        }
        const u32 cp_down = pad_now & ~pad_dir;
        const bool in_story = (ui.mode == zato::AppMode::Game && !st.show_menu && !st.show_backlog);
        if (pad_now != pad_dir) {
            pad_dir = pad_now;
            if (pad_now) {
                if (!in_story) kDown |= pad_now;
                else           kDown |= (pad_now & (KEY_DUP | KEY_DDOWN));
                pad_repeat = 0.30f;
            }
        } else if (pad_now) {
            pad_repeat -= dt;
            if (pad_repeat <= 0.0f) {
                if (!in_story) kDown |= pad_now;
                else           kDown |= (pad_now & (KEY_DUP | KEY_DDOWN));
                pad_repeat = st.show_backlog ? .22f - .001f*std::min(160, std::abs(int(cp.dy))) : .10f;
            }
        }
        const u32 nav_right_down = (kDown | cp_down) & KEY_DRIGHT;
        const u32 nav_right_held = (kHeld | pad_now) & KEY_DRIGHT;
        const u32 nav_left_down  = (kDown | cp_down) & KEY_DLEFT;
        const u32 nav_left_held  = (kHeld | pad_now) & KEY_DLEFT;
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

        // Blind recovery for cropped screens, including existing settings.
        if ((kHeld & KEY_SELECT) && st.screen_mode != 2 &&
            (ui.mode == zato::AppMode::Splash || ui.mode == zato::AppMode::FirstLangSetup ||
             (ui.mode == zato::AppMode::Title && ui.title_overlay == zato::TitleOverlay::None))) {
            st.screen_mode = 2;
            renderer.applyConfig(st);
            if (ui.mode != zato::AppMode::FirstLangSetup && !vm.saveSettings())
                logBootStep("400x240 recovery: settings write failed");
            kDown &= ~KEY_SELECT;
        }

        // Touch actions (renderer registers regions while drawing the frame).
        uint32_t touch_act = zato::TA_NONE;
        uint16_t touch_x = 0, touch_y = 0;
        (void)touch_y;
        if (!woke && (kHeld & KEY_TOUCH)) {
            touchPosition tp;
            hidTouchRead(&tp);
            touch_x = tp.px;
            touch_y = tp.py;
            const auto hit = renderer.hitTest(tp.px, tp.py);
            if (kDown & KEY_TOUCH) pressed = hit;
            if (hit != pressed) pressed = TA_NONE;
            // Only the story dock waits for release. Other screens need the tap coordinate.
            if (ui.mode != AppMode::Game || st.show_menu || st.show_backlog || st.preview_style >= 0) {
                if (kDown & KEY_TOUCH) touch_act = hit;
                pressed = TA_NONE;
            }
        } else if (pressed != TA_NONE) {
            if (ui.mode == AppMode::Game && !st.show_menu && !st.show_backlog) touch_act = pressed;
            pressed = TA_NONE;
        }

        if (!music_paused && st.cinema && (ui.mode == zato::AppMode::Title || ui.mode == zato::AppMode::Gallery || st.show_menu)) {
            if ((kDown & (KEY_A | KEY_B | KEY_START)) || touch_act != zato::TA_NONE) audio.playSound(confirm, .35f);
            else if (kDown & (KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT)) audio.playSound(button, .35f);
        }
        const bool load_screen =
            (ui.mode == zato::AppMode::Title && ui.title_overlay == zato::TitleOverlay::Load) ||
            (ui.mode == zato::AppMode::Game && st.show_menu && st.menu_tab == zato::MenuTab::LOAD);
        const bool auto_load = load_screen && !ui.confirm_kind && ((kDown & KEY_X) || touch_act == TA_LOAD_AUTO);
        if (auto_load) {
            if (vm.loadSlot(zato::ScriptVM::kAuto)) {
                ui.title_overlay = zato::TitleOverlay::None;
                st.show_menu = st.show_backlog = false;
                ui.mode = zato::AppMode::Game;
                vm.showToast(ui_text.get(UI_TOAST_LOADED, st.lang_mode));
            } else vm.showToast(ui_text.get(UI_TOAST_EMPTY, st.lang_mode));
            kDown = 0;
            pressed = TA_NONE;
            block_navigation = true;
            st.stamp_time = 0;
            touch_act = zato::TA_NONE;
        }
        if (preview_closed && now_tick-preview_closed < SYSCLOCK_ARM11/4) {
            touch_act = TA_NONE;
            kDown &= ~(KEY_A | KEY_B);
        }
        if (st.preview_style >= 0) {
            if ((kDown & KEY_B) || touch_act == TA_MENU_BACK) st.preview_style = -1;
            else if ((kDown & KEY_A) || touch_act == TA_MENU_OK) {
                st.bottom_style = uint8_t(st.preview_style);
                st.immersive = false;
                st.preview_style = -1;
                vm.saveSettings();
            } else if ((kDown & KEY_DLEFT) || touch_act == TA_PREV_PAGE)
                st.preview_style = (st.preview_style + 2) % 3;
            else if ((kDown & KEY_DRIGHT) || touch_act == TA_NEXT_PAGE)
                st.preview_style = (st.preview_style + 1) % 3;
            if (st.preview_style < 0) preview_closed = now_tick;
        } else if (!auto_load) switch (ui.mode) {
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
            if (ui.title_overlay == TitleOverlay::Music || ui.title_overlay == TitleOverlay::Journal) {
                const bool music = ui.title_overlay == TitleOverlay::Music;
                if ((kDown & (KEY_B | KEY_START)) || touch_act == TA_MENU_BACK) {
                    if (music) {
                        pauseLibrary(false);
                        audio.stopMusic(0);
                        if (title_music != kNoTex) audio.playMusic(title_music, 250, true);
                        st.selection.clear();
                    }
                    ui.title_overlay = TitleOverlay::None;
                } else if (music) {
                    if ((kDown & KEY_DLEFT) || touch_act == TA_PREV_PAGE) {
                        st.track_index = (st.track_index + st.track_count - 1) % st.track_count;
                        playSelection();
                    } else if ((kDown & KEY_DRIGHT) || touch_act == TA_NEXT_PAGE) {
                        st.track_index = (st.track_index + 1) % st.track_count;
                        playSelection();
                    } else if ((kDown & KEY_Y) || touch_act == TA_REPEAT) {
                        st.repeat_track = !st.repeat_track;
                        playSelection();
                    } else if ((kDown & KEY_A) || touch_act == TA_MENU_OK) {
                        if (audio.currentMusic() == kNoTex) playSelection();
                        else pauseLibrary(!music_paused);
                    }
                }
                break;
            }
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
                    int srow = static_cast<int>(touch_act - zato::TA_ROW0);
                    if (srow >= 0 && srow < n) {
                        st.menu_cursor = srow;
                        if (srow == n - 1) {
                            ui.title_overlay = zato::TitleOverlay::Diagnostics;
                        } else if (srow == n - 2) {
                            ui.title_overlay = zato::TitleOverlay::None;
                            startIntroOrTitle(zato::AppMode::Title);
                        } else {
                            int dir = srow == 2 ? RenderState::panelTap(touch_x)
                                                : (touch_x < 148 ? -1 : 1);
                            applySettingsCursor(st, audio, renderer, vm, dir);
                        }
                    }
                } else {
                    moveSetting(st, kDown, touch_act);
                    if (st.menu_cursor == n - 1 && (kDown & KEY_A)) {
                        ui.title_overlay = zato::TitleOverlay::Diagnostics;
                    } else if (st.menu_cursor == n - 2 && (kDown & KEY_A)) {
                        ui.title_overlay = zato::TitleOverlay::None;
                        startIntroOrTitle(zato::AppMode::Title);
                    } else {
                        int dir = ((kDown & KEY_DRIGHT) || (kDown & KEY_A)) ? 1
                                  : ((kDown & KEY_DLEFT) ? -1 : 0);
                        if (dir) applySettingsCursor(st, audio, renderer, vm,
                            st.menu_cursor == 2 && (kDown & KEY_A) ? 0 : dir);
                    }
                }
                break;
            }
            if (ui.title_overlay == zato::TitleOverlay::Load) {
                if (ui.confirm_kind != 0) {
                    if ((kDown & KEY_A) || touch_act == zato::TA_MENU_OK) {
                        if (ui.confirm_kind == 2 && vm.deleteSlot(ui.confirm_slot)) {
                            slots[ui.confirm_slot] = vm.slotInfo(ui.confirm_slot);
                            ui.has_save = vm.hasAnySave();
                            vm.showToast(ui_text.get(UI_TOAST_DELETED, st.lang_mode));
                        }
                        ui.confirm_kind = 0;
                        ui.confirm_slot = -1;
                    } else if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                        ui.confirm_kind = 0;
                        ui.confirm_slot = -1;
                    }
                    break;
                }
                if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                    ui.title_overlay = zato::TitleOverlay::None;
                } else {
                    if (kDown & KEY_DLEFT)  st.menu_cursor = (st.menu_cursor + 11) % 12;
                    if (kDown & KEY_DRIGHT) st.menu_cursor = (st.menu_cursor + 1) % 12;
                    if (kDown & KEY_DUP)    st.menu_cursor = (st.menu_cursor + 9) % 12;
                    if (kDown & KEY_DDOWN)  st.menu_cursor = (st.menu_cursor + 3) % 12;
                    if ((kDown & (KEY_L | KEY_R)) || touch_act == zato::TA_PREV_PAGE || touch_act == zato::TA_NEXT_PAGE)
                        st.menu_cursor = (st.menu_cursor + 6) % 12;
                    if (touch_act >= zato::TA_ROW0) {
                        int page = (st.menu_cursor / 6) * 6;
                        int row = static_cast<int>(touch_act - zato::TA_ROW0);
                        if (row >= 0 && row < 6 && (page + row) < 12) {
                            st.menu_cursor = page + row;
                            kDown |= KEY_A;
                        }
                    }
                    if (kDown & KEY_Y) {
                        int slot = st.menu_cursor + 1;
                        if (slots[slot].exists || slots[slot].corrupted) {
                            ui.confirm_kind = 2;
                            ui.confirm_slot = slot;
                        }
                    } else if (kDown & KEY_A) {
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

            if ((kDown & KEY_L) || touch_act == TA_LANG) {
                cycleLanguage(st, ui_text, vm, 1);
                break;
            }
            if ((kDown & KEY_X) || touch_act == TA_JOURNAL) {
                ui.title_overlay = TitleOverlay::Journal;
                break;
            }
            if (st.cleared && audio.isAudioAvailable() && ((kDown & KEY_Y) || touch_act == TA_MUSIC)) {
                library = vm.musicLibrary();
                if (!library.empty()) {
                    title_music = audio.currentMusic();
                    st.track_count = library.size();
                    st.track_index = 0;
                    ui.title_overlay = TitleOverlay::Music;
                    playSelection();
                }
                break;
            }
            const int kTitleItems = zato::Renderer::kTitleItemCount;  // 7
            if (!ui.has_save && ui.title_cursor == 1) ui.title_cursor = 0;
            if (kDown & (KEY_DUP | KEY_DDOWN)) {
                const int step = (kDown & KEY_DUP) ? kTitleItems - 1 : 1;
                do {
                    ui.title_cursor = (ui.title_cursor + step) % kTitleItems;
                } while (!ui.has_save && ui.title_cursor == 1);
            }
            if (touch_act >= zato::TA_TITLE0 && touch_act <= zato::TA_TITLE6) {
                ui.title_cursor = static_cast<int>(touch_act - zato::TA_TITLE0);
                kDown |= KEY_A;
            }
            if (kDown & KEY_A) {
                if (ui.title_cursor == 1 && !ui.has_save) break;
                st.peek_zh_toggled = false;
                switch (ui.title_cursor) {
                case 0: // New game
                    vm.restart();
                    ui.mode = zato::AppMode::Game;
                    break;
                case 1: // Continue from newest valid save.
                    vm.refreshSlotStatus();
                    for (int i = 0; i <= zato::ScriptVM::kAuto; ++i) slots[i] = vm.slotInfo(i);
                    {
                        int best = -1;
                        uint64_t best_ts = 0;
                        for (int i = 0; i <= zato::ScriptVM::kAuto; ++i) {
                            if (slots[i].exists && slots[i].timestamp >= best_ts) {
                                best_ts = slots[i].timestamp;
                                best = i;
                            }
                        }
                        if (best >= 0 && vm.loadSlot(best)) {
                            ui.mode = zato::AppMode::Game;
                        }
                    }
                    break;
                case 2: // Load -> stay in Title with TitleLoadOverlay (never leak into Game)
                    vm.refreshSlotStatus();
                    for (int i = 0; i <= zato::ScriptVM::kAuto; ++i) slots[i] = vm.slotInfo(i);
                    st.menu_cursor = 0;
                    ui.title_overlay = zato::TitleOverlay::Load;
                    break;
                case 3: // Gallery
                    ui.zoom = 1;
                    ui.pan_x = ui.pan_y = 0;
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
            const int before = ui.gallery_cursor;
            int n = vm.galleryCount();
            if (n > 0) {
                if (kDown & KEY_DLEFT)  ui.gallery_cursor = (ui.gallery_cursor + n - 1) % n;
                if (kDown & KEY_DRIGHT) ui.gallery_cursor = (ui.gallery_cursor + 1) % n;
                if (kDown & KEY_DUP)    ui.gallery_cursor = (ui.gallery_cursor + n - std::min(3, n)) % n;
                if (kDown & KEY_DDOWN)  ui.gallery_cursor = (ui.gallery_cursor + 3) % n;
                if (kDown & KEY_L)      ui.gallery_cursor = (ui.gallery_cursor + n - std::min(9, n)) % n;
                if (kDown & KEY_R)      ui.gallery_cursor = (ui.gallery_cursor + 9) % n;
                if (touch_act == zato::TA_GALLERY_PREV) ui.gallery_cursor = (ui.gallery_cursor + n - 1) % n;
                if (touch_act == zato::TA_GALLERY_NEXT) ui.gallery_cursor = (ui.gallery_cursor + 1) % n;
                if (touch_act >= zato::TA_ROW0) {
                    int cell = static_cast<int>(touch_act - zato::TA_ROW0);
                    int idx = ui.gallery_scroll + cell;
                    if (cell < 9 && idx >= 0 && idx < n) ui.gallery_cursor = idx;
                }
            }
            syncGallerySelection(ui, vm);
            if (before != ui.gallery_cursor) {
                ui.zoom = 1;
                ui.pan_x = ui.pan_y = 0;
            } else if (!ui.gallery_locked && (touch_act == zato::TA_GALLERY_OPEN || (kDown & KEY_A))) {
                ui.zoom = ui.zoom >= 2 ? 1 : ui.zoom + .5f;
                ui.pan_x = ui.pan_y = 0;
            }
            if ((kDown & KEY_B) || touch_act == zato::TA_GALLERY_BACK) {
                ui.mode = zato::AppMode::Title;
                ui.has_save = vm.hasAnySave();
            }
            break;
        }

        case zato::AppMode::Credits: {
            if (kDown & KEY_L) {
                cycleLanguage(st, ui_text, vm, 1);
            }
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
                const bool toggle = (kDown & KEY_X) || touch_act == TA_MOVIE_TOGGLE;
                if (toggle || (kDown & KEY_L) || touch_act == TA_MOVIE_SUB) {
                    st.changeMovieLanguage(toggle);
                    if (!vm.saveSettings()) logBootStep("opening preference write failed");
                }
                video_player.update();
                bool skip = (kDown & (KEY_A | KEY_B | KEY_START | KEY_SELECT)) ||
                            touch_act == zato::TA_MOVIE_SKIP;
                if (skip || !video_player.isPlaying()) {
                    video_player.close();
                    last_tick = svcGetSystemTick(); // prevent close() latency spike on first Title/Game frame
                    ui.mode = movie_return_mode;
                    ui.has_save = vm.hasAnySave();
                    st.peek_zh_toggled = false;
                    if (movie_return_mode == zato::AppMode::Game && movie_return_bgm != zato::kNoTex) {
                        audio.playMusic(movie_return_bgm, 300, true);
                        st.current_bgm_name = audio.trackName(movie_return_bgm);
                    }
                    movie_return_mode = zato::AppMode::Title;
                    movie_return_bgm = zato::kNoTex;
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
                if (ui.confirm_kind != 0) {
                    if ((kDown & KEY_A) || touch_act == zato::TA_MENU_OK) {
                        int slot = ui.confirm_slot;
                        if (ui.confirm_kind == 1) {
                            if (vm.saveSlot(slot)) {
                                slots[slot] = vm.slotInfo(slot);
                                st.slot_exists[slot] = true;
                                vm.showToast(ui_text.get(UI_TOAST_SAVED, st.lang_mode));
                            }
                        } else if (ui.confirm_kind == 2) {
                            if (vm.deleteSlot(slot)) {
                                slots[slot] = vm.slotInfo(slot);
                                ui.has_save = vm.hasAnySave();
                                vm.showToast(ui_text.get(UI_TOAST_DELETED, st.lang_mode));
                            }
                        }
                        ui.confirm_kind = 0;
                        ui.confirm_slot = -1;
                    } else if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                        ui.confirm_kind = 0;
                        ui.confirm_slot = -1;
                    }
                    break;
                }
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
                    kDown &= ~KEY_L;
                }
                if (kDown & KEY_R) {
                    st.menu_tab = static_cast<zato::MenuTab>((static_cast<int>(st.menu_tab) + 1) % 5);
                    st.menu_cursor = 0;
                    kDown &= ~KEY_R;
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
                    st.immersive = false;
                    audio.stopMusic();
                    ui.mode = zato::AppMode::Title;
                    ui.has_save = vm.hasAnySave();
                } else if (touch_act == zato::TA_MENU_EXIT) {
                    vm.saveProgress();
                    g_request_exit = true;
                } else if ((kDown & KEY_B) || (kDown & KEY_START) || touch_act == zato::TA_MENU_BACK) {
                    st.show_menu = false;
                } else {
                    if (st.menu_tab == zato::MenuTab::SAVE ||
                        st.menu_tab == zato::MenuTab::LOAD) {
                        if ((kDown & (KEY_ZL | KEY_ZR | KEY_SELECT)) || touch_act == zato::TA_PREV_PAGE || touch_act == zato::TA_NEXT_PAGE)
                            st.menu_cursor = (st.menu_cursor + 6) % 12;
                        if (kDown & KEY_DLEFT)  st.menu_cursor = (st.menu_cursor + 11) % 12;
                        if (kDown & KEY_DRIGHT) st.menu_cursor = (st.menu_cursor + 1) % 12;
                        if (kDown & KEY_DUP)    st.menu_cursor = (st.menu_cursor + 9) % 12;
                        if (kDown & KEY_DDOWN)  st.menu_cursor = (st.menu_cursor + 3) % 12;
                        if (touch_act >= zato::TA_ROW0) {
                            int page = (st.menu_cursor / 6) * 6;
                            int row = static_cast<int>(touch_act - zato::TA_ROW0);
                            if (row >= 0 && row < 6 && (page + row) < 12) {
                                st.menu_cursor = page + row;
                                kDown |= KEY_A;
                            }
                        }
                        if (kDown & KEY_Y) {
                            int slot = st.menu_cursor + 1;
                            if (slots[slot].exists || slots[slot].corrupted) {
                                ui.confirm_kind = 2;
                                ui.confirm_slot = slot;
                            }
                        } else if (kDown & KEY_A) {
                            int slot = st.menu_cursor + 1;
                            if (st.menu_tab == zato::MenuTab::SAVE) {
                                if (slots[slot].exists) {
                                    ui.confirm_kind = 1;
                                    ui.confirm_slot = slot;
                                } else if (vm.saveSlot(slot)) {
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
                            if ((kDown & (KEY_DLEFT | KEY_DRIGHT | KEY_ZL | KEY_ZR | KEY_SELECT)) ||
                                touch_act == zato::TA_PREV_PAGE || touch_act == zato::TA_NEXT_PAGE)
                                st.menu_cursor = st.menu_cursor >= 6 ? st.menu_cursor - 6 : std::min(n - 1, st.menu_cursor + 6);
                            if (touch_act >= zato::TA_ROW0) {
                                int page = (st.menu_cursor / 6) * 6;
                                int row = static_cast<int>(touch_act - zato::TA_ROW0);
                                if (row >= 0 && row < 6 && (page + row) < n) {
                                    st.menu_cursor = page + row;
                                    kDown |= KEY_A;
                                }
                            }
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
                            if (kDown & KEY_DUP)    st.gallery_index = (st.gallery_index + n - std::min(3, n)) % n;
                            if (kDown & KEY_DDOWN)  st.gallery_index = (st.gallery_index + 3) % n;
                            if (touch_act >= zato::TA_ROW0) {
                                int page = (st.gallery_index / 9) * 9;
                                int cell = static_cast<int>(touch_act - zato::TA_ROW0);
                                if (cell >= 0 && cell < 9 && (page + cell) < n) {
                                    st.gallery_index = page + cell;
                                }
                            }
                            st.gallery_tex_id = vm.galleryTexAt(st.gallery_index);
                        }
                    } else if (st.menu_tab == zato::MenuTab::SETTINGS) {
                        const int n = zato::Renderer::kSettingsItemCount;
                        if (touch_act >= zato::TA_ROW0) {
                            int srow = static_cast<int>(touch_act - zato::TA_ROW0);
                            if (srow >= 0 && srow < n) {
                                st.menu_cursor = srow;
                                if (srow == n - 1) {
                                    ui.show_diagnostics = true;
                                } else if (srow == n - 2) {
                                    st.show_menu = false;
                                    startIntroOrTitle(zato::AppMode::Game);
                                } else {
                                    int dir = srow == 2 ? RenderState::panelTap(touch_x)
                                                : (touch_x < 148 ? -1 : 1);
                                    applySettingsCursor(st, audio, renderer, vm, dir);
                                }
                            }
                        } else {
                            moveSetting(st, kDown, touch_act);
                            if (st.menu_cursor == n - 1 && (kDown & KEY_A)) {
                                ui.show_diagnostics = true;
                            } else if (st.menu_cursor == n - 2 && (kDown & KEY_A)) {
                                st.show_menu = false;
                                startIntroOrTitle(zato::AppMode::Game);
                            } else {
                                int dir = ((kDown & KEY_DRIGHT) || (kDown & KEY_A)) ? 1
                                          : ((kDown & KEY_DLEFT) ? -1 : 0);
                                if (dir) applySettingsCursor(st, audio, renderer, vm,
                                    st.menu_cursor == 2 && (kDown & KEY_A) ? 0 : dir);
                            }
                        }
                    }
                }
            } else {
                // ---- Story gameplay ----
                if (touch_act == TA_STYLE && !(kDown & KEY_ZR)) {
                    st.selectPanel(1);
                    if (!vm.saveSettings()) logBootStep("panel preference write failed");
                    break;
                }
                // Loading owns the frame, even with A, START or touch held.
                if ((kDown & KEY_ZR) || touch_act == TA_QLOAD) {
                    writeAuditLog(st, ui, audio, renderer);
                    last_sample = 0;
                    block_navigation = true;
                    skip_active = st.fast_skip = false;
                    skip_hold = skip_step = back_hold = back_step = 0;
                    pressed = TA_NONE;
                    st.stamp_time = 0;
                    if (vm.loadSlot(0)) vm.showToast(ui_text.get(UI_TOAST_LOADED, st.lang_mode));
                    else vm.showToast(ui_text.get(UI_TOAST_NO_SAVE, st.lang_mode));
                    break;
                }
                if (!st.show_backlog && toggle_focus && !st.show_menu) {
                    st.immersive = !st.immersive;
                    st.stamp_time = 0;
                    vm.showToast(st.immersive ? "Focus  /  DOWN: restore" : "Focus off");
                    break;
                }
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
                    for (int i = 0; i <= zato::ScriptVM::kAuto; ++i) slots[i] = vm.slotInfo(i);
                    st.show_menu = true;
                    st.show_backlog = false;
                    st.menu_cursor = 0;
                    break; // opening the menu consumes simultaneous story input
                }
                if ((kDown & KEY_L) || touch_act == zato::TA_LANG) {
                    cycleLanguage(st, ui_text, vm, 1);
                }
                if ((kDown & KEY_R) && st.lang_mode == zato::LangMode::BILINGUAL) {
                    vm.showToast(ui_text.get(UI_TOAST_ALREADY_BI, st.lang_mode), 1.0f);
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
                    else if ((kDown & KEY_B) && !st.hide_ui && vm.previousPage()) st.peek_zh_toggled = false;
                    else if (!vm.isWaiting() || st.hard_pause_skip_hint) vm.advance(true);
                    else st.hide_ui = !st.hide_ui;
                }
                if (st.show_backlog) {
                    if ((kDown & KEY_DUP) && st.backlog_scroll < max_scroll)   st.backlog_scroll++;
                    if ((kDown & KEY_DDOWN) && st.backlog_scroll > 0) st.backlog_scroll--;
                    if ((kDown & KEY_A) && vm.jumpToBacklogOffset(st.backlog_scroll)) {
                        st.show_backlog = false;
                        st.backlog_scroll = 0;
                        st.peek_zh_toggled = false;
                        vm.showToast(ui_text.get(UI_TOAST_ROLLBACK, st.lang_mode));
                    }
                } else if ((kDown & KEY_A) || touch_act == zato::TA_NEXT) {
                    if (st.hide_ui) st.hide_ui = false;
                    else if (!vm.state().reveal_done) vm.finishReveal();
                    else                             vm.advance(false);
                }

                // Horizontal stick drift while browsing the log must not move the VM.
                if (st.show_backlog || st.show_menu) break;
                // Instant step + smooth fast-forward (Right) and rollback (Left),
                // active across dialogue, transitions, hard pauses, and cutscenes.
                if (nav_right_down) {
                    if (st.hide_ui) {
                        st.hide_ui = false;
                    } else if (vm.isTransitioning() || !vm.isWaiting()) {
                        vm.advance(true);
                    } else if (!vm.state().reveal_done) {
                        vm.finishReveal();
                    } else {
                        vm.advance(true);
                    }
                    skip_hold = 0.0f;
                    skip_step = 0.0f;
                } else if (nav_right_held) {
                    skip_hold += dt;
                    if (skip_hold >= 0.15f) {
                        if (!skip_active) {
                            skip_active = true;
                            st.fast_skip = true;
                            vm.showToast(ui_text.get(UI_TOAST_SKIP, st.lang_mode));
                        }
                        skip_step -= dt;
                        if (skip_step <= 0.0f) {
                            skip_step = 0.065f;
                            vm.skipTransition();
                            vm.finishReveal();
                            vm.advance(true);
                        }
                    }
                } else {
                    skip_hold = 0.0f;
                    skip_step = 0.0f;
                    skip_active = false;
                    st.fast_skip = false;
                }

                if (nav_left_down) {
                    st.hide_ui = false;
                    if (vm.previousPage() || vm.rollback()) st.peek_zh_toggled = false;
                    back_hold = 0.0f;
                    back_step = 0.0f;
                } else if (nav_left_held) {
                    back_hold += dt;
                    if (back_hold >= 0.15f) {
                        back_step -= dt;
                        if (back_step <= 0.0f) {
                            back_step = 0.10f;
                            if (vm.previousPage() || vm.rollback()) st.peek_zh_toggled = false;
                        }
                    }
                } else {
                    back_hold = 0.0f;
                    back_step = 0.0f;
                }

                // The opening runs via the title sequence, not a second time in the script.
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
        if (ui.mode == zato::AppMode::Game && !st.show_menu && !st.show_backlog &&
            !st.reset_meter && !woke && !suspend_mask) {
            vm.update(dt);
            const bool zh = st.lang_mode == zato::LangMode::ZH_ONLY;
            const size_t chars = size_t(zh ? st.reveal_zh_chars : st.reveal_en_chars);
            if (st.keyclick && st.cinema && !st.reveal_done && !st.fast_skip && prev_seq == st.say_seq &&
                chars == prev_chars + 1 && now_tick - prev_click >= u64(SYSCLOCK_ARM11 * .045)) {
                std::vector<uint32_t> cp;
                zato::utf8Decode(zato::utf8Prefix(zh ? st.text_zh : st.text_en, chars), cp);
                if (!cp.empty()) {
                    uint32_t ch = cp.back();
                    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                        (ch >= 0x4e00 && ch <= 0x9fff) || (ch >= 0x410 && ch <= 0x44f)) {
                        audio.playSound(key, .22f);
                        prev_click = now_tick;
                    }
                }
            }
            prev_seq = st.say_seq;
            prev_chars = chars;
        }
        audio.update();
        st.reset_meter = st.reset_meter || woke;
        st.music_level = st.reset_meter ? 0.f : audio.musicLevel();
        if (ui.mode == AppMode::Game && !woke && !suspend_mask && !st.reset_meter) {
            if (st.fast_skip || (kDown & (KEY_A | KEY_B))) st.stamp_time = 0;
            else st.stamp_time = std::max(0.f, st.stamp_time-dt);
            vm.recordReading(dt);
        } else st.stamp_time = 0;
        st.progress = float(vm.pc()) / std::max<uint32_t>(1, vm.instructionCount());
        st.tape = audio.trackName(audio.currentMusic());
        renderer.updateParticles(dt, st.snow_mask);

        // A mode/menu/overlay switch invalidates the previous frame's touch regions.
        const bool menu_changed = st.show_menu != prev_menu;
        if (ui.mode != prev_mode || ui.title_overlay != prev_title_overlay ||
            st.show_menu != prev_menu || st.show_backlog != prev_backlog) {
            pressed = TA_NONE;
            if (prev_menu || prev_backlog) block_navigation = true;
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
        st.reset_meter = false;

        ++frame_counter;
        if (!last_sample || woke || menu_changed || now_tick-last_sample >= 60ULL*SYSCLOCK_ARM11 ||
            static_cast<int>(ui.mode) != log_mode) {
            if ((ui.mode == AppMode::Game || log_mode == int(AppMode::Game)) && st.stamps &&
                !vm.saveJournal()) logBootStep("reading journal write failed");
            last_sample = now_tick;
            writeAuditLog(st, ui, audio, renderer);
            log_mode = static_cast<int>(ui.mode);
        }
    }

    writeAuditLog(st, ui, audio, renderer);
    if (st.stamps && !vm.saveJournal()) logBootStep("reading journal write failed");
    g_video_ptr = nullptr;
    aptUnhook(&g_apt_cookie);
    if (ui.mode == zato::AppMode::Game) vm.saveProgress();  // never clobber saves from Title
    video_player.close();
    vm.shutdown();
    renderer.shutdown();
    audio.shutdown();
    writeAuditLog(st, ui, audio, renderer);
    romfsExit();
    return 0;
}
