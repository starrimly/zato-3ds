## v4.1.0 · 下屏与片头操作

- 阅读时轻触下屏顶部的风格名即可切换电台、九宫格和苏联档案。在设置中用左右键直接保存，或按 **A** 预览，再按 **A** 确认、**B** 取消。若下屏正显示正文，按 **SELECT** 将正文移回上屏。
- 电台增加短波刻度、指针和五段电平显示。快速读档与风格切换同时触发时，优先读档。
- 片头按 **L** 选择英语、双语或中文，按 **X** 开关字幕。关闭字幕时也可以切换语言。首次手选前跟随剧情语言，手选后独立保存。双语模式使用中文控件。
- 沿用 v4.0 的存档和阅读记录。升级前建议备份 SD 卡上的 `/3ds/zato-3ds/`，安装前请用 `SHA256SUMS.txt` 核对 CIA。

## Lower screen and opening controls

- Tap the panel name to cycle through the radio, grid and archive. In Settings, use Left or Right to apply immediately, or **A** to preview, **A** to confirm and **B** to cancel. Press **SELECT** to move dialogue back to the top screen.
- The radio adds a shortwave dial, tuning needle and five-segment meter. Quick load takes priority over a simultaneous panel tap.
- **L** selects English, bilingual or Chinese for the opening. **X** toggles subtitles. Changing language keeps hidden subtitles off. The opening follows the story language until you pick one explicitly. Bilingual mode uses Chinese controls.
- Existing saves and reading records carry over. Back up `/3ds/zato-3ds/` on your SD card and check the CIA against `SHA256SUMS.txt` before installing.

### 验证范围 / Verification

干净构建、CIA 结构与资源校验、十章剧情、20 次快速读档、冷启动恢复及 38 首 BGM 解码测试通过。本版未在真机复核画面、立体视差、扬声器和合盖恢复。

The clean build and CIA checks passed. Host tests covered all ten chapters, 20 quick loads, cold-start recovery and decoding 38 music tracks. Display, stereoscopic depth, speaker playback and sleep recovery remain unverified on hardware for this build.
