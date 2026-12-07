# 02. Z.A.T.O. 3DS 终极原生移植版 — 技术架构与开发任务书 (v1.0)

## 一、产品定位与核心体验目标

打造一款**在 New 3DS 上体验超越 Steam 原版、具备第一方原生掌机质感**的《Z.A.T.O.》独立版本：

1. **首页原生体验（Home Menu Native）**
   - 独立 `.cia`（附带 `.3dsx` 调试版），专属 TitleID（`0x000400000F5A4100`）。
   - **3D 动态 Banner**：分层景深（背景极光雪夜 + 中景 Vorkuta-5 建筑剪影 + 前景 Z.A.T.O. Logo），配 3 秒循环主题旋律 BCWAV。
   - 48×48 SMDH 图标与中/英双语标题元数据。
2. **双语与实时一键切换（默认英语）**
   - **三种显示模式**（`L` 键或下屏一键循环，0 ms 无缝生效）：
     1. **EN（默认）**：纯英文原版演出。
     2. **EN + ZH（双语）**：**上英下中**排版（上方英文主视觉高对比度，下方中文柔和副色调 + 独立字号），同一句台词通过 `line_id` 精确同步。
     3. **ZH**：纯中文沉浸模式。
   - **长按 `R` 键查译**：纯英模式下按住 `R` 即时浮现对应中文译文，松开消失。
   - **字幕位置切换（`Select` 键）**：支持「上屏传统 ADV 对话框」与「上屏全屏纯 CG + 下屏双语阅读器」一键切换。
3. **New 3DS 硬件性能极致压榨**
   - **800×240 宽屏高清模式（默认）**：利用 New 3DS 上屏物理 800 横向子像素渲染超锐利双语文字。
   - **真 3D 立体景深模式**：推动 3D 滑块自动平滑切换至 400×240 立体双目渲染（背景 / 立绘 / 雪花粒子 / 对话框 4 层视差）。
   - **60 FPS 零卡顿**：ETC1/ETC1A4 硬件压缩纹理 + Core 1 异步前瞻预加载（Lookahead = 6~8 句）。
   - **零爆音音频**：DSP-ADPCM 硬件解码 + 节拍网格乐句平滑切歌 + `APT` 休眠钩子零欠载恢复。

---

## 二、系统架构设计

```text
[PC 端离线编译管线 (tools/)]
  Steam .rpa ──► rpa_unpack.py ──► raw_steam_assets/
       │
       ├──► rpyc_extract.py ──► AST 解析 ──► translations/en.json + zh_cn.json (逐句 ID 对齐)
       │                                 └──► baked_romfs/script.zbin (静态二进制指令流)
       ├──► tex_baker.py    ──► 缩放/锐化/ETC1(A4) ──► baked_romfs/tex/*.t3x
       ├──► audio_baker.py  ──► FFmpeg校验 + DSP-ADPCM ──► baked_romfs/snd/*.adp + tempo.json
       └──► font_packer.py  ──► 字符集裁剪 ──► baked_romfs/font/en.bcfnt + zh.bcfnt

[3DS 端原生引擎 (source_engine/, C++17 + libctru + Citro2D/Citro3D + NDSP)]
  ├── Core 0 (主线程 60 FPS): 输入处理 / 剧本状态机 / Citro2D 双屏渲染 / 雪花粒子 / 3D 视差
  ├── Core 1 (预加载线程):     前瞻扫描未来 6 句指令 / 异步读取 RomFS / 上传纹理至环形缓冲
  └── Core 2 / DSP (音频):     双通道 BGM 硬件 ADPCM 流式解码 + 交叉淡入淡出 + SFX 混音 + APT 休眠钩子
```

---

## 三、开发任务书与里程碑（WBS）

| 里程碑 | 核心交付物 | 验收标准 |
| :--- | :--- | :--- |
| **M0：立项与环境** | 初始化 `D:\Workspace\zato-3ds`、推送 GitHub 隐私仓库 `starrimly/zato-3ds`、完成 Steam RPA 全量解包分析与 3DS 编译链（devkitPro/Docker/WSL）就绪 | 隐私仓库可 `git push`；`arm-none-eabi-gcc` / `tex3ds` / `makerom` / `bannertool` 全部可用 |
| **M1：PC 资产编译器** | `rpa_unpack.py`、`rpyc_extract.py`、`script_compiler.py`、`tex_baker.py`、`audio_baker.py`、`zh_cn.json` 翻译对齐表 | 16 个 `.rpyc` 100% 提取无报错；506 图全转 `.t3x`；81 音频（含 `heart.ogg`）全转 `.adp` 且波形校验通过 |
| **M2：3DS 原生核心引擎** | C++17 引擎框架、`.zbin` 虚拟机、ETC1 异步预加载器、NDSP 流式音频 + APT 休眠钩子 | 实机 60 FPS 跑通 `ep1`；单帧渲染 < 8 ms；合盖休眠 30 秒开盖 0 欠载 |
| **M3：双语与双屏 UX** | 800×240 宽屏渲染、EN / EN+ZH(上英下中) / ZH 一键切换、长按 R 查译、下屏触控控制台、Backlog、12 槽存档与 CG 画廊（`album`） | 切换语言延迟 < 16 ms（1 帧内）；中英文排版无截断/重叠；存档读写与章节跳转 100% 正常 |
| **M4：原生 3DS 包装与 3D 特效** | 4 层立体 3D 视差渲染、雪花粒子系统、`date1`–`date7` 原生动画、3D 立体 Banner + 首页 BGM + SMDH 打包为 `.cia` | 首页图标/3D Banner/BGM 正常展示；推动 3D 滑块景深自然无重影 |
| **M5：实机审计与终极优化** | 通过 ftpd 推机 `10.125.19.40` 实测、性能/内存/音频日志自动化审计、缺陷修复与 v1.0 Release 打标 | 连续运行零崩溃、预加载命中率 > 98%、音频 underrun = 0、GitHub 隐私仓同步至最优状态 |

---

## 四、按键与触控规范

| 按键 / 触控 | 功能 |
| :--- | :--- |
| `A` / 触摸上屏映射区 | 推进对话 / 确认 |
| `B` | 隐藏/显示对话框（纯赏 CG）或取消菜单 |
| `L` | 实时循环切换语言：**EN（默认） → 上英下中（EN+ZH） → ZH** |
| `R`（长按） | 临时浮现中文译文（查词模式） |
| `Select` | 切换字幕容器：**上屏对话框 ↔ 下屏纯文阅读器（上屏纯图）** |
| `Start` | 打开系统菜单（存档/读档/章节跳转/CG画廊/音频与字号设置） |
| `X` / `Y` | `X`: 打开双语历史回顾（Backlog）；`Y`: 开启/关闭自动播放（Auto） |
| `ZL` / `ZR`（New 3DS） | `ZL`: 快存（Quick Save）；`ZR`: 快读（Quick Load） |
