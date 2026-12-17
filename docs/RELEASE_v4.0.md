# Z.A.T.O. 3DS v4.0 · 完整体验打磨版

下载附件 **zato-3ds.cia**，安装前请备份 SD 卡上的 `/3ds/zato-3ds/`。已有剧情存档和下屏偏好可以继续使用。已安装 v3.1.0 RC2 的玩家无需重复安装，两版 CIA 内容相同。

## 阅读与音乐

- 默认下屏仍为短波电台，五格电平跟随正在播放的音乐。设置中可预览电台、九宫格和苏联档案，A 应用，B 撤销。
- 正文按 **方向键下** 切换沉浸模式，保留正文与译诗。双语对白和阅读器按完整句子预排，减少短句单独翻页。
- 标题按 **X** 查看阅读档案。十章印章首次解锁时显示，回读不重复计入已读句数。记录独立保存在 `reading.bin`，不追溯旧档历史。
- 通关后在标题按 **Y** 进入音乐鉴赏。左右切换 38 首曲目，A 暂停或继续，Y 切换单次与循环并从曲首重播，B 返回。

## 兼容性与稳定性

- **上屏只显示左半边时**，跳过片头后，在标题主菜单单独按住 SELECT，恢复 400 × 240 2D。新配置默认使用该模式。仍可在设置中选择宽屏或自动立体模式。
- 调整 CSND 播放时钟与缓冲回填时机，NDSP 改用六块缓冲。加强休眠唤醒、快读和菜单切换时的输入隔离。
- 已通过 887 个包内文件校验、十章自动遍历、38 首循环音乐解码测试和 11,951 条对白翻译检查。RG Cube 上的 Citra-MMJ、Azahar RF 及不同安卓设备的实际听感仍待更多实测。

## English

Back up `/3ds/zato-3ds/` before installing **zato-3ds.cia**. Existing saves and preferences carry over. The binary matches v3.1.0 RC2.

- Press **Down** during dialogue for focus mode. The default radio now follows the music. Preview all three lower-screen layouts in Settings.
- Press **X** at the title for reading statistics and chapter stamps. After finishing the story, press **Y** for the 38-track music room.
- If the top screen is cropped, hold **SELECT** alone at the title menu to restore 400 × 240 2D. This release also updates audio buffering, sleep recovery and quick-load controls.
- Host tests covered all ten chapters and 38 looping tracks. RG Cube display compatibility and Android audio still need device-specific confirmation.
