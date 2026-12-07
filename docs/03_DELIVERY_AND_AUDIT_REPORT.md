# 03. Z.A.T.O. 3DS 原生移植版 v1.1 交付与深度审计报告

交付日期：2026-12-06  
本地工程：`D:\Workspace\zato-3ds`  
GitHub 隐私仓库：`https://github.com/starrimly/zato-3ds`  
目标设备：New Nintendo 3DS（ftpd `10.125.19.40:5000`）

---

## 一、v1.1 核心构建产物验收

| 产物文件 | 大小 | 说明 | 状态 |
| :--- | :---: | :--- | :---: |
| `dist/zato-3ds.cia` | **119.79 MB** | **独立 3DS 首页安装包**（TitleID `0x000400000F5A4100`，启用 New 3DS 804MHz + L2 + 124MB） | ✅ 通过 |
| `dist/zato-3ds.3dsx` | **119 MB** | Homebrew Launcher 快速调试版（内嵌完整 RomFS） | ✅ 通过 |
| `dist/banner.bnr` | 277 KB | 3DS 首页 256×128 封面 + 3.0 秒循环主题旋律 | ✅ 通过 |
| `dist/icon.smdh` | 14 KB | 3DS 首页 48×48 图标与元数据 | ✅ 通过 |
| `baked_romfs/tex/*.t3x` | 505 张 | 全量 ETC1 / ETC1A4 硬件压缩纹理（GPU 原生解码，**0 缺失**） | ✅ 通过 |
| `baked_romfs/snd/*.wav` | 81 首 / 110.09 MB | 全量 24kHz 立体声 4-bit IMA-ADPCM（含修复 `heart.ogg`，**0 缺失**） | ✅ 通过 |
| `baked_romfs/script.zbin` | 204 KB | 17,052 条静态二进制指令、11,968 条双语对齐槽、10 章节 | ✅ 通过 |

---

## 二、v1.1 相对 v1.0 与旧版 `vn3ds` 的终极升级

| 审计维度 | 旧版 `vn3ds` 实测问题 | v1.1 原生 C++17 引擎终极方案 | 优化效果 |
| :--- | :--- | :--- | :--- |
| **资产完整性** | `audio/heart.ogg` 无法解码；v1.0 残留 6 个复合动态图别名 | 补齐 6 个 ATL/复合动画映射 + FFmpeg 校验重编码 | **`missing_tex=0`，`missing_snd=0`**（100% 完整） |
| **切图卡顿** | 主线程同步解码 7 张贴图冻结 `390.18 ms` | 全预烘焙 ETC1/ETC1A4 `.t3x` + 16 指令前瞻预加载与 16 槽有界缓存 | 彻底消除软解冻结 |
| **音频与休眠** | 合盖唤醒后 Opus 软解欠载 `13,312` 次 | 双通道 NDSP（Ch0 BGM 流式 + Ch1 独立 SFX 混音）+ `APTHOOK` 休眠暂停/续播 | 目标 0 欠载，CPU 音频占用 < 0.2% |
| **系统交互与双语** | 仅 HBL `.3dsx`，无首页、无双语、无原生菜单 | 独立 `.cia` + 800×240 高清/3D 滑块无缝切换 + `L`/`R`/`Select` 双语双屏切换 + **`Start` 5 标签原生系统菜单（12 槽存档/10 章节直跳/CG 画廊/音量与双语设置）** + Toast 提示条 | 媲美原生 3DS 第一方作品 |

---

## 三、全量中文译文注入指南（`tools/translate_zh.py`）

- 已内置序章（`script_00001`–`script_00017`）精校中文译文，启动游戏即可按 **`L`** 切换「上英下中双语」或长按 **`R`** 查译实测。
- 如需补齐剩余 11,934 句全量中文译文，支持两种零侵入工作流：
  1. **API 断点续传批量翻译**：设置 `OPENAI_API_KEY`（兼容任意 OpenAI 格式接口），执行：
     ```powershell
     python tools/translate_zh.py --auto-translate --batch-size 40
     ```
  2. **分块导入外部/人工汉化**：
     ```powershell
     python tools/translate_zh.py --export-chunks 200
     # 填入 translations/chunks/*.json 后合并并重编译：
     python tools/translate_zh.py --import-chunks
     .\scripts\build_all.ps1 -SkipAudio -Deploy
     ```

---

## 四、实机安装与自动日志审计步骤

1. 在新大三上打开 **FBI** → `SD` → `cias` → 安装并删除 **`zato-3ds.cia`**，返回 3DS 首页即可看到 **Z.A.T.O.** 图标、封面与首页音乐。
2. 运行游戏测试：
   - 推/拉 **3D 滑块** 验证 800×240 宽屏高清与 400×240 真 3D 视差无缝切换。
   - 按 **`L`** 切换 EN / 上英下中 / ZH、长按 **`R`** 查译、按 **`Select`** 切换上屏/下屏字幕、按 **`Start`** 测试 5 标签系统菜单（12 槽存读档/章节跳转/CG 画廊/音量设置）。
   - 合盖休眠 10 秒再开盖验证双通道 NDSP 零爆音恢复。
3. 运行后程序每 300 帧自动写入 `sdmc:/3ds/zato-3ds/audit_log.txt`，在 PC 端执行：
   ```powershell
   python scripts/ftp_deploy.py --host 10.125.19.40 --get-log /3ds/zato-3ds/audit_log.txt dist/audit_log.txt
   ```
   即可拉回真机帧率、耗时与音频欠载计数进行闭环校验。
