# Z.A.T.O. for Nintendo 3DS · v3.0.1

## 阅读和操作

- 片头按 **X** 关掉字幕，再按一次恢复原来的选择。**L** 依次切换跟随游戏、英文、双语、中文、关闭。想跳过片头，点下屏右侧的「跳过片头」。
- 读到长段落时，按 **左** 或 **B** 翻回上一页，自动阅读会暂停。回到第一页后，按 **B** 隐藏对话框。
- 存档、读档、章节和设置都有翻页箭头。按 **SELECT** 也可以换页。旧的手动档仍可使用，更新前请备份 SD 卡里的 `/3ds/zato-3ds/`。
- 纯净原版模式会保留电影增强的偏好。切回电影增强后，打字声、暗角和说话人高亮沿用之前的设置。

## Reading and controls

**X** toggles opening subtitles and restores your last choice. **L** cycles through the game language, English, bilingual, Chinese and off. The opening has its own language setting.

Press **Left** or **B** to reread a page and pause auto play. Use the arrows or **SELECT** to turn pages in Save, Load, Chapters and Settings. Back up `/3ds/zato-3ds/` before updating.

<details>
<summary>构建与回归测试记录</summary>

使用已有音视频和场景素材重新生成脚本、字体与缩略图，执行 `scripts/build_all.ps1 -ReuseMedia`。下表中的宿主渲染使用设备桩，编译覆盖的交互和视觉效果仍需在设备上确认。

| 优先级 | 文件与改动 | 本次验证 |
| --- | --- | --- |
| P0 | audio_engine.h/.cpp、video_player.cpp 共享设备锁，NDSP 四缓冲，BGM 线程优先级数值加一，10 ms 轮询，按 IMA 块容量解码 | audio_probe.cpp 调用真实解析、解码和两种填充函数。38 首每首 4 次 NDSP 提交均为 4068 帧，CSND 20 个半环含跨循环点，共 760 个半环均为 16272 帧，零填充为 0。调度、爆音和视频伴音待设备试听 |
| P1 | main.cpp、renderer.h/.cpp、ui_strings.py 独立片头字幕，按会话保存，关闭时跳过字幕绘制 | 宿主命中测试覆盖空白区、字幕和跳过按钮，实体键编译通过 |
| P1 | font.cpp 跨标签按词折行、去行首空格、长词拆分 | 真实字体表英文折行、跨标签、长词和中文分页测试通过 |
| P1 | main.cpp、renderer.cpp 纯净模式灰显并拦截三个从属选项 | 交叉编译通过，颜色与按键待设备检查 |
| P1 | script_vm.h/.cpp 保留跨页无等待标志 | 在真实无等待指令上设三页，前两次自动翻页保持程序计数器，第三次进入下一指令 |
| P1 | poem_overlay.cpp、renderer.cpp 诗句折行、英文模式隐藏译诗、恢复提示 | 宿主遍历两首诗各两张卡片，屏幕边缘与透明度待目测 |
| P1 | main.cpp、renderer.h/.cpp 存读档和章节页码及翻页 | 存档、读档、章节翻页触区及设置翻页、禁用行、确认框触控隔离测试通过，实体键编译通过 |
| P2 | tex_baker.py、script_compiler.py、renderer.cpp 缩略图按纹理编号查找 | 260 张全屏纹理均有缩略图，46 个画廊映射通过。Old 3DS 显存峰值未测 |
| P2 | renderer.cpp 对话框阴影与通关日期跟随前景偏移，font.cpp 富文本阴影透明度乘 0.8 | 交叉编译通过，立体效果待目测 |
| P2 | script_vm.cpp 读档单次停乐、日期索引限制为 0 至 6 | CRC、迁移、手动档、自动档与通关标志跨进程检查通过 |
| P2 | main.cpp、renderer.cpp 无存档禁用继续，首次语言提示跟随光标 | 禁用触区测试通过，语言提示编译通过 |
| P2 | main.cpp、renderer.cpp 对话、NVL、阅读器页码与回翻 | 全剧情经过 4007 次分页等待，手动回翻暂停自动阅读测试通过，实体键待设备确认 |

## 发布门禁

- devkitARM 干净构建 0 警告、0 错误，Windows makerom 打包成功。Gate 1 逐文件比对 887 项，ExHeader 优先级 48，保留 12/14 px 三页 A8 图集和 11008 个字形。
- Gate 2 跑完 10 章，教室与咖啡馆立绘检查均为 1。分别模拟丢失零填充、英文换行、无等待推进证据，校验器均拒绝。
- 欠载计数现于 NDSP 重新提交前采样。旧版实机日志中的 0 次欠载可能有漏计。
- 本轮未在 Android Azahar、Old 3DS 或 New 3DS 上试听或操作。建议实测循环接缝、快速打字声叠加淡入淡出、休眠恢复、双屏分页与立体视差。

</details>
