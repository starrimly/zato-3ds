#include "audio_engine.h"
#include "renderer.h"
#include "script_vm.h"
#include "string_table.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace zato {

// ---- Stubs for AudioEngine, FontAtlas, Renderer ----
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
void AudioEngine::playSound(uint32_t) {}
void AudioEngine::stopSound(uint32_t) {}
void AudioEngine::setMusicVolume(float v) { music_vol_ = v; }
void AudioEngine::setSoundVolume(float v) { sound_vol_ = v; }
void AudioEngine::onSuspend() {}
void AudioEngine::onResume() {}

bool FontAtlas::load(const char*, const char*) { return true; }
void FontAtlas::shutdown() {}
int FontAtlas::sizeIndex(int) const { return 0; }
float FontAtlas::measure(const std::string&, int) const { return 0.0f; }
void FontAtlas::wrap(const std::string& s, int, float, std::vector<std::string>& out) const { out = {s}; }
void FontAtlas::draw(float, float, int, const std::string&, uint32_t, float, bool) {}

size_t utf8CharCount(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

void Renderer::setWideMode(bool) {}
void Renderer::applyConfig(const RenderState&) {}
void Renderer::preloadTextureAsync(uint32_t) {}
void Renderer::clearUnusedTextures(const std::vector<uint32_t>&) {}
void Renderer::setNamedTexture(const std::string& name, uint32_t id) { named_[name] = id; }
uint32_t Renderer::namedTexture(const std::string& name) const {
    auto it = named_.find(name);
    return it != named_.end() ? it->second : kNoTex;
}
void Renderer::setManifests(std::vector<std::string> tex, std::vector<std::string> thumb) {
    tex_manifest_ = std::move(tex);
    thumb_manifest_ = std::move(thumb);
}
void Renderer::setLineTables(const StringTable* en, const StringTable* zh) {
    lines_en_ = en;
    lines_zh_ = zh;
}

} // namespace zato

int main(int argc, char** argv) {
    const std::string romfs = (argc > 1) ? argv[1] : "dist/romfs";
    const std::string save_dir = "/tmp/zato_vm_test";
    fs::remove_all(save_dir);
    fs::create_directories(save_dir + "/saves");

    zato::AudioEngine audio;
    zato::Renderer renderer;
    zato::ScriptVM vm;
    zato::UiText ui;

    assert(ui.load(romfs.c_str()) && "UiText::load failed");
    vm.setSaveRoot(save_dir);
    assert(vm.init(romfs.c_str(), &audio, &renderer) && "ScriptVM::init failed");

    const uint32_t n_inst = vm.instructionCount();
    const auto& chapters = vm.chapterNames();
    const auto& gallery = vm.gallery();
    printf("[GATE2] Loaded script.zbin: %u instructions, %zu chapters, %zu gallery entries\n",
           n_inst, chapters.size(), gallery.entries.size());
    assert(n_inst >= 17000);
    assert(chapters.size() == 10);
    assert(gallery.entries.size() == 46);

    // 1. Verify chapter name is not hardcoded "PROLOGUE" (B-18)
    vm.restart();
    assert(vm.state().current_chapter == chapters[0]);
    assert(vm.state().current_chapter != "PROLOGUE");

    // 2. Dry-run all 17,514 instructions from PC=0 to END_GAME
    uint64_t steps = 0;
    const uint64_t max_steps = 250000;
    while (!vm.hasEnded() && steps < max_steps) {
        if (vm.pendingMovieId() != zato::kNoTex) {
            vm.clearPendingMovie();
        }
        vm.update(0.1f);
        if (vm.isTransitioning()) {
            vm.skipTransition();
        }
        if (vm.isWaiting()) {
            if (!vm.state().reveal_done) vm.finishReveal();
            vm.advance();
        }
        ++steps;
    }
    printf("[GATE2] Dry-run finished in %llu steps, ended=%d, final_pc=%u/%u\n",
           static_cast<unsigned long long>(steps), vm.hasEnded() ? 1 : 0, vm.pc(), n_inst);
    assert(vm.hasEnded() && "VM did not reach END_GAME");
    assert(vm.pc() <= n_inst);

    // 3. Verify all 10 chapters are reachable
    for (uint32_t c = 0; c < chapters.size(); ++c) {
        vm.jumpToChapter(c);
        assert(vm.state().current_chapter == chapters[c]);
    }

    // 4. Verify Save v3 write + read + CRC tamper detection + enum clamping (B-10/B-12)
    vm.jumpToChapter(1);
    vm.state().lang_mode = zato::LangMode::BILINGUAL;
    vm.state().subtitle_dock = zato::SubtitleDock::BOTTOM_SCREEN;
    assert(vm.saveSlot(1));
    vm.refreshSlotStatus();
    zato::SlotInfo info = vm.slotInfo(1);
    assert(info.exists && !info.corrupted);

    // Tamper 1 byte -> must fail CRC, mark corrupted, and refuse load
    const std::string sav_path = save_dir + "/saves/slot01.sav";
    {
        FILE* f = fopen(sav_path.c_str(), "r+b");
        assert(f);
        fseek(f, 16, SEEK_SET);
        int ch = fgetc(f);
        fseek(f, 16, SEEK_SET);
        fputc(ch ^ 0xFF, f);
        fclose(f);
    }
    vm.refreshSlotStatus();
    assert(!vm.state().slot_exists[1]);
    zato::SlotInfo bad_info = vm.slotInfo(1);
    assert(!bad_info.exists && bad_info.corrupted);
    assert(!vm.loadSlot(1));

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
        assert(f);
        fwrite(&hdr, sizeof(hdr), 1, f);
        fclose(f);
    }
    assert(vm.loadSlot(2));
    assert(static_cast<uint8_t>(vm.state().lang_mode) <= 2);
    assert(static_cast<uint8_t>(vm.state().subtitle_dock) <= 1);

    // 6. Verify truncated .zstr returns false (B-20)
    {
        const std::string bad_zstr = save_dir + "/bad.zstr";
        FILE* f = fopen(bad_zstr.c_str(), "wb");
        assert(f);
        const char hdr[8] = {'Z', 'S', 'T', 'R', 5, 0, 0, 0}; // claims 5 entries, has 0
        fwrite(hdr, 1, 8, f);
        fclose(f);
        zato::StringTable st;
        assert(!st.loadFromFile(bad_zstr.c_str()));
    }

    // 7. Verify Settings v2 round-trip
    vm.state().bottom_style = 1;
    vm.state().font_size = 1;
    vm.state().depth_level = 2;
    assert(vm.saveSettings());
    vm.state().bottom_style = 0;
    vm.state().font_size = 0;
    vm.state().depth_level = 0;
    assert(vm.loadSettings());
    assert(vm.state().bottom_style == 1);
    assert(vm.state().font_size == 1);
    assert(vm.state().depth_level == 2);

    fs::remove_all(save_dir);
    printf("[GATE2 PASS] All 17,514 instructions, Save v3/CRC/enum/v2, and StringTable checks passed!\n");
    return 0;
}
