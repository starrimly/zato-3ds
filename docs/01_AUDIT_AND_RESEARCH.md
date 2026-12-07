# 01. 新大三现存 ZATO 与 Steam 源包深度审计报告

审计日期：2026-12-06  
目标设备：New Nintendo 3DS（ftpd `10.125.19.40:5000`）  
Steam 源包：`D:\Applications\Regular\Steam\steamapps\common\Z.A.T.O.  I Love the World and Everything In It`（AppID `4122860`）

---

## 一、新大三现存版本审计（`sdmc:/3ds/vn3ds/games/zato/`）

### 1.1 运行形态与历史溯源
- 现存版本并非原生 3DS 首页游戏，而是挂载在通用 Ren'Py 解释器 **`/3ds/vn3ds.3dsx`**（1,682,716 字节）下的转制包。
- `savemap.json` 记录了旧版生成源路径：
  `C:\Users\starrim\.gemini\antigravity\brain\57a67dd3-2755-4565-807f-22b9ade4e176\scratch\zato_enhanced\game`
- 资源包由 16 个 `.pak`（473 文件）+ `game.bin`（911,768 字节）+ `cover.thm`（48,008 字节）组成。

### 1.2 运行日志性能瓶颈实测（`log.txt` & `log.old.txt`）

| 缺陷项 | 日志实测数据 | 根因定位 | 新版原生引擎解决策略 |
| :--- | :--- | :--- | :--- |
| **切图/切场主线程冻结** | `frame 466: update 390.18 ms, render 361.38 ms; sync textures 7 (3584 KB, 359.91 ms), preloaded 0`；单张 `playground.ctex` 达 `214.81 ms` | 未命中预加载，主线程同步读取并软解 `.ctex` | 全纹理离线烘焙为 **ETC1/ETC1A4（`.t3x`）** 硬件压缩格式；Core 1 专用线程提前 5–8 句异步预加载到环形 VRAM/FCRAM 缓存 |
| **休眠唤醒音频欠载风暴** | `apt: suspend` 后出现 `3364641747402cd9.ogg ran dry 13312 times (decoding fell behind); opus, 64.73 ms/s` | 48 kHz Opus CPU 软解在休眠恢复时时钟与队列错位 | 全音频转码为 **DSP-ADPCM** 走 3DS 硬件 DSP 解码；挂载 `APT_HOOK_ONSUSPEND/ONRESUME` 干净暂停与断点续播 |
| **音频转码缺失** | `port-report.txt`: `audio/heart.ogg: no grid (not decodable)` | 旧管线解码器不兼容该音频编码参数 | PC 端统一使用 FFmpeg 重采样校验并输出标准 DSP-ADPCM，构建期 100% 校验非空波形 |
| **非原生首页与无双语** | 仅 `.3dsx`，无 CIA/3D Banner，无双语轨道 | 通用解释器架构限制 | 独立原生 `.cia` + 3D 动态 Banner + 首页 BGM + 原生中英双轨字幕系统 |

---

## 二、Steam 正版源包结构审计

总大小：419,272,955 字节（~400 MiB），引擎为 **Ren'Py（Python 3.9）**。

| 归档文件 | 大小 | 文件数 | 内容摘要 |
| :--- | :---: | :---: | :--- |
| `ZATO_arch.rpa` | 2.09 MB | 8 | `cour.ttf`、`gui/icon.ico`、`cache/*.rpyb`、`tl/None/common.rpym(c)` |
| `audio.rpa` | 107.31 MB | 81 | 全部 BGM、环境音、UI 音效（`audio/`） |
| `images.rpa` | 180.25 MB | 506 | `images/`（425 张立绘/CG/背景/特效）+ `gui/`（81 张界面素材） |
| `scripts.rpa` | 2.51 MB | 16 | `script.rpyc`, `ep1.rpyc`, `ep2d1.rpyc`~`ep2d7.rpyc`, `ep3.rpyc`, `album.rpyc`, `jumpepisode.rpyc`, `snowblossom.rpyc`, `screens.rpyc`, `gui.rpyc`, `options.rpyc` |

### 关键发现
1. **无内置中文翻译**：`ZATO_arch.rpa` 仅有 `tl/None/`，Steam 原版为纯英文。本项目需要构建独立的 `translations/zh_cn.json`（基于逐句唯一 `line_id` 对齐），支持在 PC 编译期直接打包进 RomFS，也支持在 SD 卡热更新译文补丁。
2. **剧本高度模块化且线性**：核心剧情清晰分布在 `ep1` → `ep2d1`..`ep2d7` → `ep3`，另含 `album`（CG 画廊）、`jumpepisode`（章节跳转）、`snowblossom`（雪花粒子特效）。这种结构极其适合静态反编译为紧凑的二进制指令流（`.zscript`），无需在 3DS 上运行 Python 解释器。
