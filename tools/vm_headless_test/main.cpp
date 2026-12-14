#include "audio_engine.h"
#include "renderer.h"
#include "video_player.h"
#include "script_vm.h"
#include "string_table.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace zato {

// Audio and video devices are absent in the host test.
bool AudioEngine::init() { return true; }
void AudioEngine::shutdown() {}
void AudioEngine::update() {}
void AudioEngine::setManifest(std::vector<std::string> m) { manifest_ = std::move(m); }
const std::string& AudioEngine::trackName(uint32_t id) const {
    static const std::string kEmpty;
    return id < manifest_.size() ? manifest_[id] : kEmpty;
}
bool AudioEngine::playMusic(uint32_t id, uint32_t, bool) { current_bgm_ = id; return true; }
void AudioEngine::stopMusic(uint32_t) { current_bgm_ = kNoTex; }
void AudioEngine::playSound(uint32_t, float) {}
void AudioEngine::stopSound(uint32_t) {}
void AudioEngine::setMusicVolume(float v) { music_vol_ = v; }
void AudioEngine::setSoundVolume(float v) { sound_vol_ = v; }
void AudioEngine::onSuspend() {}
void AudioEngine::onResume() {}

void VideoPlayer::draw(float) {}

} // namespace zato

static void check(bool ok, const char* msg) {
    if (!ok) {
        fprintf(stderr, "[GATE2 FAIL] %s\n", msg);
        std::exit(1);
    }
}

int main(int argc, char** argv) {
    const std::string romfs = (argc > 1) ? argv[1] : "dist/romfs";
    const std::string save_dir = "saves_test";
    fs::create_directories(save_dir + "/saves");

    zato::AudioEngine audio;
    zato::Renderer renderer;
    zato::ScriptVM vm;
    zato::UiText ui;

    check(ui.load(romfs.c_str()), "ui.load(romfs.c_str())");
    vm.setSaveRoot(save_dir);
    check(vm.init(romfs.c_str(), &audio, &renderer), "vm.init(romfs.c_str(), &audio, &renderer)");

    const uint32_t n_inst = vm.instructionCount();
    const auto& chapters = vm.chapterNames();
    const auto& gallery = vm.gallery();
    printf("[GATE2] Loaded script.zbin: %u instructions, %zu chapters, %zu gallery entries\n",
           n_inst, chapters.size(), gallery.entries.size());
    check(n_inst >= 17000, "n_inst >= 17000");
    check(chapters.size() == 10, "chapters.size() == 10");
    check(gallery.entries.size() == 46, "gallery.entries.size() == 46");

    if (argc == 3 && !strcmp(argv[2], "cold")) {
        check(vm.loadSlot(3), "load manual slot in new process");
        check(vm.state().lang_mode == zato::LangMode::BILINGUAL &&
              vm.state().subtitle_dock == zato::SubtitleDock::BOTTOM_SCREEN &&
              vm.state().current_chapter == chapters[1], "cold fields");
        const auto automatic = vm.slotInfo(zato::ScriptVM::kAuto);
        check(automatic.exists && automatic.chapter > 1 && automatic.chapter <= chapters.size() &&
              vm.loadSlot(zato::ScriptVM::kAuto) && vm.state().current_chapter == chapters[automatic.chapter-1],
              "cold auto chapter");
        check(vm.state().cleared, "persistent completion");
        puts("[GATE2] manual + auto + completion flag OK");
        puts("[GATE2 PASS] cold process");
        return 0;
    }
    zato::FontAtlas font;
    check(!font.load("absent.bin", "missing"), "missing font rejected");
    check(font.load((romfs + "/font/font.bin").c_str(), (romfs + "/font/atlas_%d.t3x").c_str()), "real font table");
    int si = font.sizeIndex(12);
    font.setWideMode(true);
    check(font.measure("中", si) > 0 && font.measure("\U0002FFFF", si) == font.measure("?", si)
          && font.measure("?", si) > 0, "CJK fallback");
    font.draw(0, 0, si, "中\U0002FFFF", 0xffffffff, 0);
    check(font.measure("{b}中{/b}", si) == font.measure("中", si), "style width");
    check(zato::utf8Prefix("{i}甲乙{/i}", 1) == "{i}甲", "tag-safe prefix");
    std::vector<std::string> lines;
    font.wrap("{i}one  tw{b}o{/b} three{/i}", si, font.measure("one t",si)+2, lines);
    check(lines.size() == 3 && lines[1].find("{i}") != std::string::npos &&
          lines[1].find("{b}") != std::string::npos && lines[1].find(' ') == std::string::npos &&
          zato::utf8CharCount(lines[1]) == 3 && lines[2].find("three") != std::string::npos,
          "rich word boundaries across tags");
    font.wrap("{b}abcdefghij{/b}", si, font.measure("abc",si)+2, lines);
    check(lines.size() == 4 && lines.back().find("{b}") != std::string::npos, "long word fallback");
    puts("[GATE2] rich word wrap OK");
    font.wrap("{i}甲乙丙丁戊己庚辛壬癸{/i}", si, 25, lines);
    size_t total = 0, pages = 1;
    for (size_t i=0; i<pages; ++i) {
        zato::TextBlock block, empty;
        block.lines = lines;
        zato::pageText(block, empty, i, 2, pages);
        for (auto& line : block.lines) total += zato::utf8CharCount(line);
    }
    check(total == 10 && pages > 1, "styled pages retain all characters");
    check(renderer.init(&ui, zato::HardwareProfile{}), "host renderer");
    zato::UiState screen;
    screen.mode = zato::AppMode::Game;
    auto render = [&] {
        renderer.renderFrame(vm.state(), screen, vm.backlog(), chapters, nullptr, &gallery);
        check(draw_count > 0 && draw_count <= 8192, "Citro2D draw budget");
    };
    vm.state().lang_mode = zato::LangMode::BILINGUAL;
    size_t page_count = 0;
    uint32_t cards[2] = {}, last_card = zato::kNoTex;
    bool adv = false, nvl = false, centered = false, school = false, cafe = false;
    std::vector<bool> visited(chapters.size());

    screen.mode = zato::AppMode::Movie;
    render();
    check(renderer.hitTest(160,110) == zato::TA_NONE &&
          renderer.hitTest(60,190) == zato::TA_MOVIE_SUB &&
          renderer.hitTest(240,190) == zato::TA_MOVIE_SKIP, "opening touch isolation");
    screen.mode = zato::AppMode::Title;
    screen.has_save = false;
    render();
    check(renderer.hitTest(160,100) == zato::TA_NONE, "disabled continue");
    screen.mode = zato::AppMode::Game;
    vm.state().show_menu = true;
    for (auto tab : {zato::MenuTab::SAVE, zato::MenuTab::LOAD, zato::MenuTab::CHAPTERS}) {
        vm.state().menu_tab = tab;
        render();
        check(renderer.hitTest(25,196) == zato::TA_PREV_PAGE &&
              renderer.hitTest(290,196) == zato::TA_NEXT_PAGE, "menu paging zones");
    }
    vm.state().menu_tab = zato::MenuTab::SETTINGS;
    vm.state().menu_cursor = 8;
    vm.state().cinema = false;
    render();
    check(renderer.hitTest(290,196) == zato::TA_NEXT_PAGE &&
          renderer.hitTest(160,106) == zato::TA_NONE, "settings paging and disabled rows");
    vm.state().cinema = true;
    vm.state().menu_cursor = 0;
    vm.state().menu_tab = zato::MenuTab::SAVE;
    screen.confirm_kind = 2;
    screen.confirm_slot = 1;
    render();
    check(renderer.hitTest(40,60) == zato::TA_NONE && renderer.hitTest(80,136) == zato::TA_MENU_OK,
          "modal input isolation");
    screen.confirm_kind = 0;
    screen.confirm_slot = -1;
    vm.state().show_menu = false;
    for (const auto& item : gallery.entries)
        check(item.thumb == item.tex && item.thumb < gallery.thumb_paths.size() &&
              !gallery.thumb_paths[item.thumb].empty(), "gallery thumbnail mapping");
    puts("[GATE2] opening, continue, menu touch zones and thumbnails OK");

    // 1. Verify chapter name is not hardcoded "PROLOGUE" (B-18)
    vm.restart();
    check(vm.state().current_chapter == chapters[0], "vm.state().current_chapter == chapters[0]");
    check(vm.state().current_chapter != "PROLOGUE", "vm.state().current_chapter != \"PROLOGUE\"");

    bool tested_nw = false;
    uint64_t steps = 0;
    const uint64_t max_steps = 250000;
    while (!vm.hasEnded() && steps < max_steps) {
        if (vm.pendingMovieId() != zato::kNoTex) {
            vm.clearPendingMovie();
        }
        vm.update(0.1f);
        if (vm.state().poem && vm.state().poem_text != zato::kNoTex && last_card != vm.state().poem_text) {
            last_card = vm.state().poem_text;
            ++cards[vm.state().poem-1];
            render();
        }
        if (vm.isTransitioning()) {
            vm.skipTransition();
        }
        if (vm.isWaiting()) {
            const auto& st = vm.state();
            for (size_t c = 0; c < chapters.size(); ++c)
                if (st.current_chapter == chapters[c]) visited[c] = true;
            if (st.text_en.find("You idiot!!!") != std::string::npos && st.current_chapter == chapters[1]) {
                check(!st.nvl_visible && st.window_visible, "ep1_00996 ADV after hide nvl");
                adv = true;
            }
            if (st.nvl_visible && !st.nvl_lines.empty() && st.nvl_lines.back().speaker_en.empty()) nvl = true;
            if (st.text_centered && !st.nvl_visible) centered = true;
            auto expression = [&](char actor) {
                int visible = 0, hidden = 0;
                for (const auto& l : st.cur.layers) if (l.actor == actor)
                    (st.cur.obscured(l) ? hidden : visible)++;
                render();
                check(portrait_draws >= 2 && min_opacity > .99f, "stereo stage opacity");
                check(visible == 1 && hidden >= 1, "one opaque expression per actor");
                return true;
            };
            if (st.text_en.find("even remember taking it") != std::string::npos) school = expression('g');
            if (st.text_en.find("They only had one left") != std::string::npos) cafe = expression('m');
            if (!vm.state().reveal_done) vm.finishReveal();
            render();
            if (!page_count && st.pages > 1 && !vm.isNoWait()) {
                vm.state().page = 1;
                vm.state().auto_play = true;
                check(vm.previousPage() && !st.page && !st.auto_play && !vm.previousPage(), "manual page return");
                puts("[GATE2] previous page, settings and modal isolation OK");
            }
            page_count += st.pages > 1;
            if (!tested_nw && vm.isNoWait() && !vm.isTransitioning()) {
                auto pc = vm.pc();
                vm.state().page = 0;
                vm.state().pages = 3;
                for (size_t page=1; page<=2; ++page) {
                    vm.update(.016f);
                    check(vm.pc() == pc && st.page == page && vm.isNoWait(), "nw page");
                }
                vm.update(.016f);
                check(vm.pc() != pc, "nw next instruction");
                tested_nw = true;
                puts("[GATE2] nw 3 pages OK");
            } else vm.advance();
        }
        ++steps;
    }
    check(tested_nw, "nw exercised");
    printf("[GATE2] Dry-run finished in %llu steps, ended=%d, final_pc=%u/%u\n",
           static_cast<unsigned long long>(steps), vm.hasEnded() ? 1 : 0, vm.pc(), n_inst);
    check(vm.hasEnded(), "vm.hasEnded()");
    check(vm.pc() <= n_inst, "vm.pc() <= n_inst");

    printf("adv=%d nvl=%d centered=%d school=%d cafe=%d\n", adv,nvl,centered,school,cafe);
    printf("[GATE2] paginated waits=%zu\n", page_count);
    check(page_count > 0, "long bilingual dialogue");
    printf("[GATE2] poetry cards %u + %u\n", cards[0], cards[1]);
    check(cards[0] == 2 && cards[1] == 2, "both poem cards per recording");
    check(vm.state().cleared && fs::exists(save_dir + "/save_auto.dat") &&
          vm.slotInfo(zato::ScriptVM::kAuto).exists, "automatic save and completion");
    renderer.shutdown();
    check(adv && nvl && centered, "ADV, unnamed NVL and centered SAY reached");
    check(school && cafe, "ep1_00818 + ep2d1_02621 reached");
    for (bool seen : visited) check(seen, "chapter reachable from start");
    printf("[GATE2] ADV, NVL, centered, CJK, both portraits, all chapters OK\n");
    // 3. Verify all 10 chapters are reachable
    for (uint32_t c = 0; c < chapters.size(); ++c) {
        vm.jumpToChapter(c);
        check(vm.state().current_chapter == chapters[c], "vm.state().current_chapter == chapters[c]");
    }

    // 4. Verify Save v3 write + read + CRC tamper detection + enum clamping (B-10/B-12)
    vm.jumpToChapter(1);
    vm.state().lang_mode = zato::LangMode::BILINGUAL;
    vm.state().subtitle_dock = zato::SubtitleDock::BOTTOM_SCREEN;
    check(vm.saveSlot(3), "cold fixture");
    check(vm.saveSlot(1), "vm.saveSlot(1)");
    vm.refreshSlotStatus();
    zato::SlotInfo info = vm.slotInfo(1);
    check(info.exists && !info.corrupted, "info.exists && !info.corrupted");

    // Tamper 1 byte -> must fail CRC, mark corrupted, and refuse load
    const std::string sav_path = save_dir + "/saves/slot01.sav";
    {
        FILE* f = fopen(sav_path.c_str(), "r+b");
        check(f, "f");
        fseek(f, 16, SEEK_SET);
        int ch = fgetc(f);
        fseek(f, 16, SEEK_SET);
        fputc(ch ^ 0xFF, f);
        fclose(f);
    }
    vm.refreshSlotStatus();
    check(!vm.state().slot_exists[1], "!vm.state().slot_exists[1]");
    zato::SlotInfo bad_info = vm.slotInfo(1);
    check(!bad_info.exists && bad_info.corrupted, "!bad_info.exists && bad_info.corrupted");
    check(!vm.loadSlot(1), "!vm.loadSlot(1)");

    // 5. Verify v2 save migration with out-of-range enums safely clamped (B-10)
    {
        zato::SaveSlotData hdr{};
        hdr.magic = 0x4F54415Au; // 'ZATO'
        hdr.version = 2;
        hdr.pc = 100;
        hdr.layer_count = 0;
        hdr.bgm_id = zato::kNoTex;
        hdr.lang_mode = 99;     // invalid!
        hdr.subtitle_dock = 77; // invalid!
        const std::string v2_path = save_dir + "/saves/slot02.sav";
        FILE* f = fopen(v2_path.c_str(), "wb");
        check(f, "f");
        fwrite(&hdr, sizeof(hdr), 1, f);
        fclose(f);
    }
    check(vm.loadSlot(2), "vm.loadSlot(2)");
    check(static_cast<uint8_t>(vm.state().lang_mode) <= 2, "static_cast<uint8_t>(vm.state().lang_mode) <= 2");
    check(static_cast<uint8_t>(vm.state().subtitle_dock) <= 1, "static_cast<uint8_t>(vm.state().subtitle_dock) <= 1");

    // 6. Verify truncated .zstr returns false (B-20)
    {
        const std::string bad_zstr = save_dir + "/bad.zstr";
        FILE* f = fopen(bad_zstr.c_str(), "wb");
        check(f, "f");
        const char hdr[8] = {'Z', 'S', 'T', 'R', 5, 0, 0, 0}; // claims 5 entries, has 0
        fwrite(hdr, 1, 8, f);
        fclose(f);
        zato::StringTable st;
        check(!st.loadFromFile(bad_zstr.c_str()), "!st.loadFromFile(bad_zstr.c_str())");
    }

    // 7. Verify Settings v2 round-trip
    vm.state().bottom_style = 1;
    vm.state().font_size = 1;
    vm.state().depth_level = 2;
    vm.state().keyclick = true;
    vm.state().cinema = false;
    check(vm.saveSettings(), "vm.saveSettings()");
    vm.state().bottom_style = 0;
    vm.state().font_size = 0;
    vm.state().depth_level = 0;
    vm.state().cinema = true;
    vm.state().keyclick = false;
    check(vm.loadSettings(), "vm.loadSettings()");
    check(!vm.state().cinema && vm.state().keyclick, "presentation settings");
    check(vm.state().bottom_style == 1, "vm.state().bottom_style == 1");
    check(vm.state().font_size == 1, "vm.state().font_size == 1");
    check(vm.state().depth_level == 2, "vm.state().depth_level == 2");

    check(ui.en.get(UINT32_MAX).empty(), "out of bounds");
    puts("[GATE2] CRC, migration, settings and string bounds OK");
    return 0;
}
