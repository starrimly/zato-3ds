# Z.A.T.O. // 我爱这世界及其万物

[下载 v3.0.0](https://github.com/starrimly/zato-3ds/releases/tag/v3.0.0) · [原作 Steam 页面](https://store.steampowered.com/app/4122860/) · [构建与 SHA256](README.md#release-file)

这是 FERRY（Nopanamaman）视觉小说的非官方 Nintendo 3DS 移植。上屏读故事，下屏看进度、曲目和日期。五根电平柱模拟磁带机的指针惯性。两首诗保留俄语朗诵，上屏依次呈现俄文和英文，下屏逐行显示中文。

## 按键速查

| 场景 | 操作 |
| --- | --- |
| 片头 | L 切换字幕，A 或 B 跳过 |
| 对话 | A 显示整句或翻页，B 隐藏界面，Y 自动阅读，X 打开记录 |
| 进退 | 长按右键快进，长按左键回退。记录页用摇杆浏览，A 返回所选对白 |
| 语言 | L 在英文、中英双语和简中之间切换，SELECT 切换阅读屏幕 |
| 菜单 | START 打开菜单，L 和 R 切换标签。设置中可切换纯净原版与电影增强 |
| 存档 | 手动档每页六格。读档界面按 X 读取章节自动档，ZL 和 ZR 快速存读 |
| 标题画廊 | A 循环切换原尺寸、1.5 倍和 2 倍，放大后用摇杆平移 |

更新前请备份 SD 卡的 `/3ds/zato-3ds/`。手动档沿用原格式，自动档单独写入 `save_auto.dat`。
下载后用 `Get-FileHash .\zato-3ds.cia -Algorithm SHA256` 与随包的 `SHA256SUMS.txt` 比对。

## 复查构建

准备好[原作资源与工具链](README.md#build-and-verify)后，在仓库根目录运行 `.\scripts\build_all.ps1`。
单独复跑时，`python tools/translate_zh.py --validate` 检查译文，
`python scripts/pack_cia_win.py` 生成 CIA 并执行 Gate 1，`.\scripts\verify_vm.ps1` 执行 Gate 2。
后者在主机上跑完整剧情与跨进程读档。实机画面、扬声器和合盖恢复仍需手动检查。

[构建记录](docs/build_metrics.json)中，11,951 条对白及旁白计入 11,975 个剧本字符串。字库的三张 A8 图集展开后共占 3 MiB。
[旧版实机样本](docs/pre-v3-samples.csv)仅供对照，v3 的帧率与整机内存占用待测。

原作归 FERRY 及各素材权利人所有。本项目由社区独立制作。感谢 Gemini Neon、中文译者和提供实机照片的玩家。
移植代码使用 [MIT 许可](LICENSE)，音乐、朗诵、字体与库的说明见[第三方声明](THIRD_PARTY.md)。
