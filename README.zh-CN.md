<h1 align="center">Z.A.T.O. // 3DS</h1>

<p align="center">
  <sub>
    《Z.A.T.O. // I Love the World and Everything In It》的 Nintendo 3DS / 2DS 全系列非官方原生引擎移植<br>
    C++17 原生自研（New 3DS 增强型单包），不使用 Ren'Py 运行时，也不经过模拟器
  </sub>
</p>

<p align="center">
  <a href="README.md">English</a> |
  <strong>简体中文</strong>
</p>

<p align="center">
  <img alt="平台：全系 6 机种 3DS/2DS" src="https://img.shields.io/badge/Platform-Old%20%26%20New%203DS%2F2DS-A33A3A?style=flat-square">
  <img alt="引擎：C++17 与 libctru" src="https://img.shields.io/badge/Engine-C%2B%2B17%20%26%20libctru-335C81?style=flat-square">
  <img alt="版本：v2.2.0" src="https://img.shields.io/badge/Release-v2.2.0-E8D47A?style=flat-square">
  <a href="LICENSE"><img alt="许可证：MIT，仅限代码" src="https://img.shields.io/badge/License-MIT%20%28Code%20Only%29-2F6B4F?style=flat-square"></a>
</p>

<p align="center"><img src="docs/assets/promo.png" alt="在新 Nintendo 3DS 上运行的 Z.A.T.O." width="92%"></p>

## 关于

《Z.A.T.O. // I Love the World and Everything In It》是 Steam 上的免费视觉小说（AppID [4122860](https://store.steampowered.com/app/4122860/)）。本项目在 New Nintendo 3DS 上运行你从自己的 Steam 副本中提取的游戏数据。引擎以 C++17 从零编写，依赖 libctru、Citro2D、Citro3D、NDSP 与 libjpeg；3DS 端不包含 Ren'Py。

转换在 PC 上离线完成。Python 工具链将剧本编译为 `.zbin` 字节码，生成逐句对齐的 `.zstr` 字符串表，把纹理烘焙成 `.t3x`，并将音频转码为 IMA-ADPCM。3DS 运行时只读取这些烘焙结果，不解析原始脚本，也不做资源格式转换。

## v2.1 机器实测账本（`docs/build_metrics.json`）

| 维度 | 实测指标 | 说明 |
| --- | --- | --- |
| **自研引擎规模** | **8,193 行** C++17 + **6,098 行** Python | 零 Ren'Py 运行时，18 个 C++ 文件 + 19 个离线工具 |
| **剧本字节码** | **17,514 条指令**（`214,319 B`） | 10 章节、13 段动画、46 张 CG 画廊、0 缺失资产 |
| **双语汉化覆盖** | **11,975 / 11,975（100.0%）** | 首次启动语言初选屏 + 游戏中 `L` 键零延迟切换 |
| **真宽屏与 3D** | **209 张** `800×240` ETC1 全屏底图（共 528 张 `.t3x`） | 宽屏 1:1 物理子像素直出 + 4 层可调裸眼 3D 视差 |
| **字库常驻内存** | **5 页图集（5.0 MiB A8）** | 16,860 个字形（常规 + 宽屏 12/14/16px 全量 CJK 覆盖） |
| **零静音双音频** | **NDSP 主通道 + CSND 自动回退** | 84 个 24kHz IMA-ADPCM 音频，缺 `dspfirm.cdc` 照样出声 |
| **全系机种兼容** | **全系列 6 机种单包通吃** | Old 3DS/XL/2DS（64MB Compact 档）+ New 3DS/XL/2DS XL（804MHz Full 档） |
| **打包与门禁** | **`151.79 MiB` CIA** / `122,928 B` 3D Banner | Gate 1 二进制门禁 & Gate 2 全 17,514 指令无头压测通过 |

## 渲染与硬件

- **全系 6 机种自适应分级**：启动期通过 `APT_CheckNew3DS` 与 `CFGU_GetSystemModel` 构建 `HardwareProfile`，New 3DS/XL/New 2DS XL 解锁 804 MHz / L2 与 40 槽 20 MiB 纹理缓存；Old 3DS/XL/2DS 自动启用 `Compact` 16 槽 8 MiB 缓存、150 粒子预算与 `libjpeg` 1/2 IDCT 视频快解。
- **真 800×240 宽屏与 4 层可调 3D**：96 张 16:9 全屏背景与 CG 按物理 `800×240` ETC1 烘焙，宽屏模式下 1:1 锐利直出，400×240 模式下由 GPU 硬件 2× 超采样抗锯齿；推上 3D 滑块在正片、标题与画廊同步呈现 4 层立体景深（支持柔和/标准/深邃 3 档调节）。
- **苏联模拟胶片双屏 UI**：接入 23 张原作 GUI 资产与九宫格拉伸，采用暖琥珀金 `#E8D47A` + 苏联暗红 `#9E2A2B` 配色、亮度抠底章节印章、去白边 CRT 磁带存档槽（Save v3 含 CRC32 与枚举校验），提供默认苏联档案副屏、可选快捷面板与下屏纯净阅读器。

## 音频与视频

- **NDSP + CSND 零静音双后端**：优先初始化 `ndspInit()`；若实机未导出 `sdmc:/3ds/dspfirm.cdc`，自动无缝回退到原生 `csndInit()` 并在线性堆受限时阶梯降级 SFX 槽位，开箱即响。
- **58 秒片头视频**：`libjpeg` 软解 MJPEG（New 3DS 全解 `400×240`，Old 3DS 原生 `1/2 IDCT` `200×120`），以 24 kHz IMA-ADPCM 音频采样为主时钟自动跳帧保同步。

## 阅读与操作

下屏为触控面板，提供语言切换、字幕位置、快存/快读、自动播放、Backlog 和系统菜单；主要按键如下。

| 操作 | 功能 |
| --- | --- |
| `L` | 循环切换语言：EN → EN+ZH → ZH |
| 长按 `R` | 临时显示中文译文 |
| `Select` | 切换字幕位置：上屏字幕，或下屏文字配干净上图 |
| `A` | 推进对话；当前句未显示完时先补全 |
| `B` | 隐藏界面 |
| `X` | Backlog |
| `Y` | 自动播放 |
| `ZL` / `ZR` | 快存 / 快读 |
| `Start` | 系统菜单（存档槽、章节跳转、画廊、设置） |
| `十字键左 / 右`（或摇杆） | 单步回退 / 前进（可直接跳过转场与暂停），按住即顺滑快退 / 快进 |
| `Start` + `Select` | 退出到 HOME 菜单或 Homebrew Launcher |

英文台词由本地 Steam 数据生成，不纳入仓库。仓库附带 11,951 句社区简体中文译文，位于 `translations/zh_cn.json`，在构建时写入游戏，运行时不会联网下载。语言切换即时生效，并随游戏设置保存。

## 从源码构建

仓库只包含引擎与工具链，不包含原作的美术、音频、视频、英文剧本（编译好的 `.cia` 安装包可直接前往 GitHub Releases 页面下载）。如需自行构建，请先准备 Steam 免费原作（AppID `4122860`）。

### 环境要求

- Windows 10/11 与 PowerShell。`pack_cia_win.py` 调用 Windows 原生 `makerom.exe`。
- Python 3，需安装 Pillow、NumPy、requests；音频和视频烘焙要求 `ffmpeg` 位于 `PATH`。
- Docker Desktop，以及 `devkitpro/devkitarm:latest` 镜像。
- 通过 Steam 合法获取的游戏副本。

### 步骤

1. 用 Steam 安装游戏，找到安装目录下的 `game` 文件夹。
2. 将 `.rpa` 解包，并把脚本 IR 提取到被 Git 忽略的 `raw_steam_assets/`：

   ```powershell
   python .\tools\rpa_unpack.py --steam-game-dir "D:\Steam\steamapps\common\Z.A.T.O.  I Love the World and Everything In It\game"
   python .\tools\rpyc_extract.py
   ```

3. 烘焙资源、交叉编译并打包：

   ```powershell
   .\scripts\build_all.ps1
   ```

`build_all.ps1` 会依次烘焙纹理、剧本、Banner 和音频，调用 devkitARM 容器编译，再执行 `scripts/pack_cia_win.py`。产物写入 `dist/`：`zato-3ds.cia` 和 `zato-3ds.3dsx`。

如果只想单独运行容器编译，可使用下面的命令；`docker.exe` 路径请按本机安装位置调整：

```powershell
& "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "${PWD}:/work" devkitpro/devkitarm:latest bash -lc "sed -i 's/\r$//' /work/scripts/docker_build_3ds.sh && bash /work/scripts/docker_build_3ds.sh"
python .\scripts\pack_cia_win.py
```

CIA 必须在 Windows 上打包，因为 `makerom.exe` 是 Windows 程序。文件缺失时，`pack_cia_win.py` 会自动下载，并在打包后校验 ExHeader。

安装时，将 `.3dsx` 复制到 SD 卡的 `/3ds/zato-3ds/`，用 Homebrew Launcher 启动；也可以将 `.cia` 用 FBI 安装。

## 仓库结构

```text
source_engine/   C++17 引擎、Makefile 与生成的 UI 字符串头文件
tools/           离线烘焙工具：RPA/RPYC、纹理、剧本、音频、视频与 Banner
scripts/         一键构建、容器编译、CIA 打包与 ftpd 推送
translations/    社区中文 zh_cn.json；en.json 在本地生成并被忽略
assets_native/   Banner、图标与 zato.rsf；生成文件被忽略
docs/            架构笔记、审计报告和宣传图
```

`dist/`、本地 `release/`、`translations/en.json` 以及 `assets_native/` 下的生成文件均被 Git 忽略；`assets_native/zato.rsf` 保留在版本控制中。

## 说明

- 主要目标平台为 New 3DS / New 3DS XL，800×240 宽屏与裸眼 3D 视差依赖其视差屏障屏幕。
- 在 2DS / New 2DS XL（无视差屏障）上，引擎会回退到 400×240，并关闭宽屏与 3D 输出。
- 菜单、画廊和存档界面按 3DS 双屏重新实现，没有逐像素复刻 Ren'Py 界面。
- 项目没有联网功能。

## 版权与免责声明

- 原作《Z.A.T.O. // I Love the World and Everything In It》的全部美术、音乐、剧本及相关知识产权归原作者 **FERRY // NOPANAMAMAN** 所有。
- 本项目是由 **starrim** 制作的第三方非官方技术移植，仅用于 3DS 自制软件开发学习与技术交流，严禁任何商业用途。
- 本仓库源码目录不分发任何受版权保护的原游戏资产；预编译的 `.cia` 安装包发布于 GitHub Releases 页面。
- 如版权方认为本项目存在不当或侵权之处，请通过 Issue 或直接联系作者；作者会第一时间配合处理或下架。

`LICENSE` 中的 MIT 许可证仅覆盖本仓库的原创引擎与工具链源码，不覆盖原游戏资产；许可证末尾附有第三方版权排除说明。

## 致谢

- 原作、美术、音乐与剧本：FERRY // NOPANAMAMAN。
- 原生引擎、工具链与打包：starrim。
- 简体中文译文：社区贡献者。
- 构建依赖 devkitPro/devkitARM、libctru、Citro2D、Citro3D、NDSP 与 libjpeg。
