<p align="center">
  <img src="docs/assets/promo.png" alt="在新 Nintendo 3DS 上运行的 Z.A.T.O." width="92%">
</p>

<h1 align="center">Z.A.T.O. // 3DS</h1>

<p align="center">
  <em>1986 年冬，沃尔库塔-5 号保密行政区——为 Nintendo 3DS / 2DS 从零重写。</em>
</p>

<p align="center">
  <img alt="平台：全系 6 机种 3DS/2DS" src="https://img.shields.io/badge/Platform-全系%206%20机种%203DS%2F2DS-A33A3A?style=flat-square">
  <img alt="引擎：自研 C++17 与 libctru" src="https://img.shields.io/badge/Engine-自研%20C%2B%2B17%20%26%20libctru-335C81?style=flat-square">
  <img alt="文本：英/中/双语 100%" src="https://img.shields.io/badge/Text-英%2F简中%2F双语%20100%25-8C5A2B?style=flat-square">
  <a href="https://github.com/starrimly/zato-3ds/releases/tag/v4.1.2"><img alt="版本：v4.1.2" src="https://img.shields.io/badge/Release-v4.1.2-E8D47A?style=flat-square"></a>
  <a href="LICENSE"><img alt="许可证：MIT，仅限代码" src="https://img.shields.io/badge/License-MIT%20%28仅限代码%29-2F6B4F?style=flat-square"></a>
</p>

<p align="center">
  <a href="README.md">English</a> · <strong>简体中文</strong>
</p>

<p align="center">
  <a href="https://github.com/starrimly/zato-3ds/releases/tag/v4.1.2">下载 v4.1.2</a> ·
  <a href="docs/RELEASE_v4.1.2.md">v4.1.2 更新说明</a> ·
  <a href="docs/ENGINE_V3.md">引擎技术记录</a> ·
  <a href="https://store.steampowered.com/app/4122860/">Steam 原作页面</a>
</p>

---

将 FERRY 创作的苏联保密行政区悬疑视觉小说 **《Z.A.T.O. // 我爱这世界及其万物》**（*Z.A.T.O. // I Love the World and Everything In It*）以原生方式带到全系 Nintendo 3DS 与 2DS 掌机上。

本项目并非套壳运行 Ren'Py，而是将全十章原作脚本编译为自定义字节码，由从零编写的 **C++17 + `libctru` / `Citro2D` 原生引擎** 驱动。上屏以可选裸眼 3D 或 800 × 240 宽屏呈现 1986 年冬夜的雪景与立绘，下屏化身一台实时运转的**苏联短波收音机与档案台**，同步显示当前播送曲目、故事日期与阅读进度。

## v4.1.2 · 修复 HOME 菜单提示音异常

[下载 CIA](https://github.com/starrimly/zato-3ds/releases/download/v4.1.2/zato-3ds.cia) · [校验文件](https://github.com/starrimly/zato-3ds/releases/download/v4.1.2/SHA256SUMS.txt) · [更新说明](docs/RELEASE_v4.1.2.md)

**如果在 v4.1.1 的 HOME 菜单上只听到嘀嘀声，请安装 v4.1.2。** 新版横幅保留了 [LowVH 剪辑的《Light》](https://github.com/starrimly/zato-3ds/issues/2) 的左右声道，已在 New Nintendo 3DS XL 实机上确认播放正常。旧存档和阅读记录可以继续使用。

### 下屏与阅读操作

**切换下屏风格**　在标题或游戏内打开「设置 → 下屏风格」。点当前名称或按 **A**，就会按电台 → 九宫格 → 苏联档案的顺序切换并保存。也可以按左右键或点箭头。三个面板都保留底部菜单，阅读时已移除顶部的风格名和切换热区。

**先看效果**　按 **X** 或点「X 预览」，用左右键选风格，**A** 应用、**B** 取消。应用风格时会退出专注模式并将正文移回上屏。按 **SELECT** 可恢复下屏阅读，译诗结束后面板会自动恢复。

**回顾与读档**　回顾列表和可回退的对白同步保留最近 128 条。读档、跳章后会清除上一段的回顾并暂停自动阅读。没有快存时，快读按钮会变灰。

**片头语言**　按 **L** 或点「语言」切换英语、双语、中文。双语和中文使用中文控件。**X** 单独开关字幕。关闭字幕后切换语言，字幕仍保持关闭。手选的片头语言会跨重启保存，之后更改剧情语言也不会覆盖它。

**短波电台**　默认电台新增 4600–4650 kHz 刻度盘、调谐指针和五段电平。下方三个按钮分别切换语言、打开回顾和进入菜单。

| 想做什么 | 在哪里操作 |
| --- | --- |
| 安静阅读 | 正文按 **↓** 隐去常驻控件，再按一次恢复。下屏正文和译诗仍会显示 |
| 看阅读进度 | 标题按 **X** 查看已读对白、有效阅读时间、上次章节和十枚章节印章 |
| 重听配乐 | 通关后在标题按 **Y** 打开 38 首曲目的音乐鉴赏。左右选曲，**A** 暂停，**Y** 切换循环，**B** 返回 |
| 恢复完整上屏 | 如果画面只显示左半边，在标题主菜单单独按住 **SELECT**。新配置默认使用 400 × 240 2D |

升级沿用旧存档。新增阅读记录保存在 `/3ds/zato-3ds/reading.bin`，沿用 v4.0 的记录。

## 核心亮点

- **专为双屏掌机设计的阅读体验**：默认采用经典上屏对白，按 **SELECT** 即可一键将对白移至下屏，把整块上屏完整留给 CG 与演出画面；设置中可随时切换**电影增强**（打字声、暗角、说话人高亮）与**纯净原版**，切换后完整保留偏好。
- **英 / 简中 / 中英双语即时切换**：全篇 **11,951 条对白**（11,975 条剧本字符串）100% 汉化覆盖，并通过逐句人名核对与富文本标签校验。阅读中按 **L** 随时切换语言，按住 **R** 即可临时对照另一语种。
- **完整片头演出与原声俄语诗朗诵**：30 fps 竖直片头动画配备独立开关字幕（**X** 一键开关，**L** 切语言，下屏独立防误触按钮）；两首核心诗作保留原作俄语朗诵，在简中与双语模式下于下屏随声音逐行浮现译文；修复教室/咖啡馆同位叠层立绘变淡问题，同时保持回退与旧存档兼容。
- **全系 6 款机种自适应与显存精控**：自动识别 Old 3DS / 2DS（`400 × 240` 紧凑内存档）、New 2DS XL（`800 × 240` 宽屏）及裸眼 3D 机型并跟随 3D 滑块实时调整景深；为存档与画廊预烘焙 **260 张专用缩略图**，避免在 Old 3DS 上挤占场景纹理缓存。
- **音乐播放**采用 6 × 4068 帧 NDSP 缓冲。CSND 按硬件分频跟踪播放进度，在回填时避开即将播放的区域。38 首循环曲目均通过宿主解码测试。
- **双门禁自动化验真**：每次发版均经 **Gate 1**（CIA 内 887 项 RomFS 逐文件比对与 ExHeader 校验）与 **Gate 2**（宿主无头 VM 跑完 17,514 条全剧指令、冷进程跨进程读档、富文本按词折行、`{nw}` 跨页推进与 38 首 BGM 探针）双重验证。

## 工程规模与实测数据

| 维度 | 当前验证基线（`v4.1.2` 正式版） |
| --- | --- |
| **自研代码量** | **16,643 行** — 22 个 C++17 引擎源文件（9,688 行）+ 24 个 Python 编译/烘焙/门禁脚本（6,955 行） |
| **剧本虚拟机** | **17,514 条字节码指令**（`.zbin v2`，214 KB）· 10 章节 · 13 组动画 · 46 项画廊 · 0 缺失资源 |
| **本地化与字库** | **11,951 条对白 / 11,975 条总文本**（100% 汉化）· **11,004 个字形**（中/英/俄）压入 **3 张 A8 图集（仅占 3.0 MiB 内存）** |
| **烘焙资源** | **528** 张 ETC1 纹理（含 **209** 张原生 `800 × 240` 宽屏）· **260** 张缩略图 · **82** 个 WAV（**38** 首无缝循环 BGM）· 3D HOME 横幅（`237,120 B`） |
| **实机表现** | `v3.0.0` 于 New 3DS XL 序章至第一章 10 次采样中位帧率 **59.8 FPS**（59.5–59.9 FPS），片头播放 **1,741 帧**无迟到帧记录 |

## 按键速查（`v4.1.2`）

| 场景 | 操作说明 |
| --- | --- |
| **片头动画** | **X** 开关字幕（记住上次选择）· **L** 循环切换英语、双语和中文 · **A / B** 或点击下屏右侧「跳过片头」跳过 |
| **阅读对话** | **A** 显示整句或翻页 · **左键 / B** 回翻上一页并暂停自动阅读 · 第一页按 **B** 隐藏对话框 · **Y** 自动阅读 · **X** 历史记录 |
| **快进与语言** | 长按 **右键** 快进 · 长按 **左键** 回退 · **L** 切换英/双语/简中 · 按住 **R** 临时对照 · **SELECT** 切换上下屏阅读 |
| **系统菜单** | **START** 打开菜单 · **L / R** 切换顶栏标签 · 点击翻页箭头或按 **SELECT** 在存档、读档、章节、设置中换页 |
| **存档与快捷** | **12 格手动档**分 2 页 · 读档页按 **X** 读取独立章节自动档（`save_auto.dat`）· 阅读时 **ZL / ZR** 快速存读（New 系列） |
| **标题画廊** | **A** 循环切换 `1× / 1.5× / 2×` 缩放 · 摇杆平移查看细节 |

> 升级前请先备份 SD 卡中的 `/3ds/zato-3ds/` 目录。手动档沿用原有格式，章节自动档单独保存于 `save_auto.dat`，互不覆盖。

## 内核与构建管线

```
Steam 原作资源 (.rpa / .rpyc / 音视频)
   │
   ├─► tools/rpa_unpack.py + rpyc_extract.py       解包原作脚本与媒体资源
   ├─► tools/script_compiler.py + translate_zh.py  编译 .zbin v2 字节码 + 校验中英文本表
   ├─► tools/tex_baker.py + font_baker.py          烘焙 ETC1 纹理 (400/800px)、260 缩略图与 3 页 A8 字库
   └─► tools/audio_baker.py + video_baker          转码块对齐 IMA-ADPCM 音频与 30 fps 竖直片头
          │
          ▼
   source_engine/（原生 C++17 · libctru · Citro2D · NDSP/CSND）
   ├─ ScriptVM       17,514 指令虚拟机、回退栈、CRC 校验存档
   ├─ Renderer       2D / 800px 宽屏 / 裸眼 3D 自适应渲染、富文本按词折行、双屏收音机 UI
   ├─ AudioEngine    线程化 6 缓冲 NDSP + 块对齐 CSND 流式播放与共享设备锁
   └─ VideoPlayer    独立字幕轨与硬件时钟同步的 30 fps 片头播放器
```

### 从源码构建与验证

准备好[原作资源与工具链](README.md#build-and-verify)后，在仓库根目录运行 `.\scripts\build_all.ps1` 即可完成全链路构建。常用单独验证命令：

- 译文核查：`python tools/translate_zh.py --validate`
- Gate 1（CIA 打包与 RomFS 逐文件校验）：`python scripts/pack_cia_win.py`
- Gate 2（无头 VM 全剧遍历 + 跨进程读档 + 38 首 BGM 零填充探针）：`.\scripts\verify_vm.ps1`
- 发布一致性总检：`python tools/verify_release.py`

> 安装前请用 `Get-FileHash .\zato-3ds.cia -Algorithm SHA256` 与随包 `SHA256SUMS.txt` 比对。详细机读指标见 [docs/build_metrics.json](docs/build_metrics.json)。实机像素、裸眼 3D 视差、扬声器听感与合盖休眠恢复仍需在真机上复核。

## 致谢与许可

- 感谢 [LowVH](https://github.com/LowVH) 为 HOME 菜单横幅剪辑《Light》。
- **原作版权**：原作由 **FERRY (Nopanamaman)** 创作，所有原始剧本、美术、音乐与配音版权均归各自权利人所有。本项目由社区独立制作，与原作团队及任天堂无关。
- **社区鸣谢**：感谢中文汉化社区、提供实机测试照片的各位玩家，以及 Gemini Neon。
- **开源许可**：本移植引擎与构建工具代码采用 [MIT 许可证](LICENSE)；音乐、朗诵、字体与第三方库声明见 [THIRD_PARTY.md](THIRD_PARTY.md)。
