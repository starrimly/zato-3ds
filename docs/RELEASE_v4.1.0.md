## v4.1.0 · 下屏切换与回读修复

2026 年 12 月 19 日更新，沿用 v4.1.0。已安装先前版本的玩家请重新下载 `zato-3ds.cia` 和 `SHA256SUMS.txt`。安装前核对校验值，建议先备份 SD 卡上的 `/3ds/zato-3ds/`。存档和阅读记录格式不变。

- **下屏风格**　在标题或游戏内的「设置 → 下屏风格」点当前名称或按 **A**，即可切换电台、九宫格和苏联档案并保存。左右键和箭头也可直接切换。阅读时移除了三个面板顶部的风格名和触摸区，保留底部菜单。
- **预览**　按 **X** 或点「X 预览」，用左右键浏览，**A** 应用、**B** 取消。应用后退出专注模式，正文回到上屏。按 **SELECT** 可以再次将正文移到下屏。
- **回顾与读档**　修复长时间阅读后回顾选中行与回退位置错位，以及读档后续写对白缺少回退位置的问题。读档、跳章会清除旧回顾和隐藏状态，停止自动阅读。无快存时快读按钮置灰。同时轻触下屏正文和按 **A** 只推进一次。
- **电台与片头**　保留短波刻度、调谐指针和五段电平。片头按 **L** 选英语、双语或中文，按 **X** 独立开关字幕。手选语言会跨重启保留。
- **审计日志**　记录下屏选择和保存结果，退出时单独记录资源释放情况，避免把关闭音频后的状态重复计入游戏帧率。

## v4.1.0 · Lower screen and reading history fixes

The December 19, 2026 update keeps the v4.1.0 version number. Download both `zato-3ds.cia` and `SHA256SUMS.txt` again. Verify the checksum and back up `/3ds/zato-3ds/` on the SD card before installing. Existing saves and reading records carry over.

- **Bottom Panel** — Open **Settings → Bottom Panel** from the title or in-game menu. Tap the current name or press **A** to cycle through Radio, Quick Grid and Soviet Archive. Left/Right and the arrows also save immediately. The redundant panel shortcut and its touch target are gone. Each layout keeps its bottom menu button.
- **Preview** — Press **X** or tap **X View** and use Left/Right to browse. Press **A** to apply or **B** to cancel. Applying a panel exits Focus mode and moves dialogue to the top screen. **SELECT** moves it back.
- **Backlog and saves** — Rewinding now returns to the selected line even when history fills up. A restored multi-part sentence has a rollback target. Loading a save or jumping chapters clears old history, restores hidden dialogue and pauses auto play. Quick Load stays disabled until a quick save exists. Pressing **A** and tapping the reader together advances only once.
- **Radio and opening** — The radio retains its shortwave dial, tuning needle and five-segment meter. During the opening, **L** selects English, bilingual or Chinese and **X** toggles subtitles independently. Your selection survives a restart.
- **Audit log** — Panel changes include the save result. Shutdown reports resource counts separately so the last gameplay frame is counted only once.

### 验证范围 / Verification

干净构建和 CIA 校验通过，逐一比对了 887 个 RomFS 文件。电脑端测试覆盖两个设置入口、触摸与按键切换、十章剧情、回顾满载回退、连续 20 次快速读档、冷启动恢复和 38 首配乐解码。本次修订包尚未在实机安装验证，画面、立体视差、扬声器及合盖恢复仍需实机复核。

The clean build and CIA checks passed, including a comparison of all 887 RomFS files. Host tests covered both settings menus, touch and button input, all ten chapters, rewinding with a full history, 20 quick loads, cold-start recovery and 38 music tracks. This revision still needs an on-device check of the display, stereoscopic depth, audio and sleep recovery.
