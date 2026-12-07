# Z.A.T.O. 3DS 原生移植项目 — 完整技术交接文档

**交接日期**：2026-12-06  
**本地工作区**：`D:\Workspace\zato-3ds`  
**GitHub 隐私仓库**：`starrimly/zato-3ds`（`main` 分支，最新提交 `e1d8af1`）  
**目标实机**：New Nintendo 3DS（Luma3DS CFW，ftpd 地址 `10.125.19.40:5000`）  
**当前状态**：高风险 / 未跑通真机主流程（CIA 启动链刚修复两轮致命异常，v1.3 尚未实机验证；核心引擎渲染、UI、字体、3D 首页 Banner、全量汉化均未达到原生级交付标准）

---

## 1. 当前最致命的未解决问题（按优先级排序）

### P0（阻塞）：实机尚未成功进入游戏画面，必须先解耦「引擎 Bug」与「CIA RSF 打包 Bug」

历史实机测试踩坑记录：
1. **v1.1 实机现象**：通过 FBI 安装 `zato-3ds.cia` 后，点击图标进入蓝色 `Homebrew` 启动画面并**永久卡死**，包括 HOME 键在内的所有按键失效，只能长按电源键强关。
   - **已定位根因**：`assets_native/zato.rsf` 的 `SystemControlInfo.Dependency` 中误写入了不存在的 sysmodule `fs: 0x0004013000001102L`，导致系统 PM 进程管理器无限等待依赖启动；同时 `Logo` 写成了 `Homebrew`。
2. **v1.2 实机现象**：去掉 `fs` 依赖并将 `Logo` 改为 `Nintendo` 后，成功播放原生 3DS 启动波浪并进入 `main()`，但随即 **Arm11 Core 0 崩溃（`data abort`，Translation - Page）**：
   - 崩溃现场：`PC = 0x001134B8`、`LR = 0x00116804`、`FAR = 0x1FF57FFE`（Write）。
   - 实机日志 `sdmc:/3ds/zato-3ds/audit_log.txt` 停在：
     ```
     [ZATO-3DS v1.2 BOOT] start
     [ZATO-3DS v1.2 BOOT] romfsInit ok
     ```
   - **已定位根因**：崩溃发生在 `audio.init()` -> `ndspInit()` 尝试写入 DSP 硬件共享内存 `0x1FF57FFE` 时，因为 `assets_native/zato.rsf` 缺少 `MemoryMapping: 1ff00000-1ff7ffff` 导致进程页表未映射 DSP RAM。
3. **v1.3 当前状态（未验证）**：
   - Commit `e1d8af1` 已在 `assets_native/zato.rsf` 与 `tools/banner_assets.py` 中补上 `MemoryMapping: 1ff00000-1ff7ffff` 并重新打包了 `dist/zato-3ds.cia`（119.77 MiB），**但尚未推送到新大三验证**（原推机任务 `a110` 未执行）。
   - **高危预警**：
     - 当前 `assets_native/zato.rsf` 属于手工拼装版本，仍存在非标准项（例如不必要的 `IoAccessControl: - FsMountNand`、未与官方/社区成熟 Homebrew CIA 模板逐项核对 `ServiceAccessControl` / `SystemCallAccess` / `MemoryMapping`）。**强烈建议接手后直接用社区成熟标准 RSF（如 `Universal-Updater` / `FBI` / `devkitPro` 标准应用模板）替换重写**。
     - **强烈建议先测 `.3dsx` 或 PC 模拟器（Azahar/Citra），再测真机 `.cia`**：把 `dist/zato-3ds.3dsx` 推到 `/3ds/zato-3ds/zato-3ds.3dsx` 从 Homebrew Launcher 启动，或直接在 PC 上用 Azahar/Citra 加载运行。先 100% 隔离「C++ 引擎代码问题」和「CIA RSF 权限问题」。

### P1（体验核心差距）：首页 Banner 仍为小尺寸 2D 平面图，未实现 3D 立体旋转效果

- **当前现状**：`dist/banner.bnr` 是通过 `bannertool makebanner -i assets_native/banner.png -a assets_native/banner_audio.wav` 生成的。`bannertool -i` 底层仅生成一个单面 2D 矩形贴图，在 3DS 首页停留界面显示偏小且**没有任何 3D 立体旋转/多图层景深动画**。
- **用户真实预期**：类似《火焰纹章 if》《勇者斗恶龙》等原生 3DS 游戏的首页停留效果——**开启 3D 滑块后有明显立体分层、3D 标志缓慢旋转/呼吸浮动、特色立体标题**。
- **正确实现路径**：必须构造包含真实 3D 网格与 `CANM` 关键帧旋转/浮动动画的 `.cgfx`（BCMD / CGFX）文件，再通过 `bannertool makebanner -ci custom.cgfx -a banner_audio.wav -o banner.bnr` 封装（可借助 Ohana3DS / EveryFileExplorer / SPICA / Blender + CTR_Banner 模板制作）。

### P1（未实机验证的引擎渲染与排版隐患）

以下 C++17 引擎代码虽然零警告编译通过，但**从未在真机屏幕上实际渲染过一帧**，极可能存在严重视觉与逻辑缺陷：
1. **宽屏模式（`gfxSetWide(true)`）坐标系风险**：`renderer.cpp` 默认开启 `gfxSetWide(true)`（800x240），但 `renderTopEye()` 内所有背景缩放、立绘坐标、文本框宽高均硬编码为 `400.0f x 240.0f`。需在模拟器或真机验证 Citro2D 在宽屏下是否正常映射、文字是否清晰不畸变。
2. **中文字体与字符集风险**：`renderer.cpp` 仅调用 `C2D_FontLoadSystem(CFG_REGION_CHN)` 回退到 `TWN/JPN/USA`。如果新大三是日版/美版系统，系统字库将**缺失大量简体汉字**（表现为方块/乱码）。最终方案应打包自定义精简 `.bcfnt`（按剧本实际出现的汉字子集裁剪生成，放入 `romfs:/font.bcfnt`）。
3. **立绘尺寸与构图未校准**：`renderer.cpp` 中角色立绘直接以 `y = 240.0f - img.subtex->height`、固定 X 槽位 `{200, 100, 300, 200}` 绘制，未根据 `tex_baker.py` 的实际输出尺寸做比例缩放校验，可能出现立绘过大裁切或位置错乱。
4. **缺少原生标题画面与演出细节**：
   - 启动直接进入序章第一句台词，**没有标题主菜单**（原版 `gui/main_menu.png` 等美术素材未接入）。
   - 所有对话框、下屏控制台、Start 菜单均用纯色矩形 `C2D_DrawRectSolid` 硬画，未接入 Steam 原版 UI 美术。
   - `OP_WITH_TRANS`（`dissolve` / `fade` / `vpunch` / `hpunch`）在 `script_vm.cpp` 中**尚未实现对应视觉效果**（`executeUntilWait` 中未处理 `OP_WITH_TRANS`）。
   - `OP_SCENE` 的黑屏/白屏（`flags == 1`）与淡入淡出（`bg_fade`）在 `renderer.cpp` 中未实际应用 alpha 混合。
   - `AudioEngine::playMusic` / `stopMusic` 的 `fade_ms` 淡入淡出参数目前被忽略（`/*fade_ms*/`）。

### P2（内容完整度）：全量中文译文尚未注入

- Steam 正版仅含英文文本（`11,951` 句）。
- 目前 `translations/zh_cn.json` 仅包含序章前 **17 句**（`script_00001`–`script_00017`，占比 `0.14%`），其余 `11,934` 句未翻译（引擎自动回退显示英文）。
- 已写好断点续传批量翻译脚本 `tools/translate_zh.py`（含术语表、分块导出/导入、OpenAI 兼容 API 批量翻译），但尚未跑全量翻译。

---

## 2. 工程目录与资产盘点

```text
D:\Workspace\zato-3ds\
├── assets_native/            # 3DS 首页与打包配置（已入 Git）
│   ├── icon.png              # 48x48 首页图标
│   ├── banner.png            # 256x128 透明镂空 Z.A.T.O. 标题图（目前仅 2D）
│   ├── banner_audio.wav      # 3.0s 首页循环旋律（截取自 daily.mp3）
│   └── zato.rsf              # makerom RSF 配置文件（待用标准模板彻底审查）
├── baked_romfs/              # 本地烘焙产物（.gitignore 忽略，不入 Git）
│   ├── tex/*.t3x             # 505 张 ETC1/ETC1A4 硬件压缩纹理（已编译完成）
│   ├── snd/*.wav             # 81 首 24kHz 立体声 4-bit IMA-ADPCM（总计 110.09 MB，含修复 heart.ogg）
│   ├── script.zbin           # 204 KB 静态字节码（17,052 条指令，10 章节，0 缺失贴图/音频）
│   └── *.zstr                # 英文/中文台词表、说话人表、纹理/音频路径清单
├── dist/                     # 最终构建产物（.gitignore 忽略）
│   ├── zato-3ds.cia          # 119.77 MB（v1.3，已加 DSP 映射，未推机测试）
│   ├── zato-3ds.3dsx         # 118.62 MB（v1.2 ELF + 完整 RomFS，可直接用于 HBL/模拟器测试）
│   ├── zato-3ds.elf          # 3.04 MB（带调试符号，可供 arm-none-eabi-addr2line 反查）
│   ├── banner.bnr / icon.smdh
│   └── romfs_win/            # Windows makerom.exe 打包用的 RomFS（NTFS Junction 挂载 tex/snd）
├── raw_steam_assets/         # 解包自 Steam 正版的原始资产（611 文件，.gitignore 忽略）
├── source_engine/            # 3DS 原生 C++17 + Citro2D/Citro3D/NDSP 引擎源码（已入 Git）
│   ├── Makefile
│   ├── include/              # zato_types.h, audio_engine.h, renderer.h, script_vm.h
│   └── src/                  # main.cpp, audio_engine.cpp, renderer.cpp, script_vm.cpp
├── tools/                    # PC 端 Python 烘焙与工具链（已入 Git）
│   ├── rpa_unpack.py         # Steam .rpa 解包
│   ├── rpyc_extract.py       # .rpyc AST 反序列化与台词提取
│   ├── tex_baker.py          # 505 张图预处理 + .t3s 生成
│   ├── audio_baker.py        # 81 首音频 FFmpeg 压制 24kHz 4-bit IMA-ADPCM
│   ├── script_compiler.py    # 静态编译 script.zbin + *.zstr（已清零全部缺失资产）
│   ├── banner_assets.py      # 生成 icon/banner/audio/zato.rsf
│   ├── translate_zh.py       # 中文翻译进度统计、校验、分块导入导出、API 批量翻译
│   ├── fetch_cia_tools.py    # 拉取 Linux bannertool / makerom
│   ├── linux_bin/            # 容器用 bannertool (x86_64)（.gitignore 忽略）
│   └── win_bin/              # Windows 原生 makerom.exe v0.19.0（.gitignore 忽略）
├── scripts/                  # 构建、打包、部署脚本（已入 Git）
│   ├── docker_build_3ds.sh   # devkitpro/devkitarm 容器内编 .t3x / .elf / .3dsx / .bnr / .smdh
│   ├── pack_cia_win.py       # Windows 下调用 makerom.exe 打包 dist/zato-3ds.cia
│   ├── ftp_deploy.py         # 带 .part 原子写入、10% 进度、远端字节校验的 ftpd 推机脚本
│   └── build_all.ps1         # 一键全量构建入口
├── translations/             # en.json (11,951 句)、zh_cn.json (目前 17 句)
└── docs/                     # 01_AUDIT_AND_RESEARCH.md, 02_ARCHITECTURE_AND_TASKBOOK.md, 03_DELIVERY_AND_AUDIT_REPORT.md
```

---

## 3. 构建与部署环境备忘（避坑指南）

1. **Docker 交叉编译**：
   - 本机已安装 Docker Desktop `27.5.1`，已拉取官方镜像 `devkitpro/devkitarm:latest`（内置 `arm-none-eabi-g++`、`tex3ds`、`3dsxtool`、`smdhtool`、`libctru`、`citro2d`、`citro3d`）。
   - **PATH 坑（防 `VERIFY_STUCK`）**：`docker` 不在系统 `PATH` 中，直接执行 `docker ...` 会报命令不存在并在工头验收中触发 `VERIFY_STUCK`。**所有命令与 `--verify-cmd` 必须使用完整路径**：`"C:\Program Files\Docker\Docker\resources\bin\docker.exe"`（PowerShell 中写为 `& "C:\Program Files\Docker\Docker\resources\bin\docker.exe" ...`，详见根目录 `AGENTS.md`）。
   - **GLIBC 坑**：`devkitpro/devkitarm:latest` 容器基础镜像是 Debian Bookworm（GLIBC 2.36），而下载的 Linux 版 `makerom v0.19.0` 需要 GLIBC 2.38，因此在容器内不能运行 `makerom`，**CIA 打包必须在 Windows 宿主机运行 `python scripts/pack_cia_win.py`**。
   - **行尾符坑**：Windows 下编辑 `scripts/docker_build_3ds.sh` 会产生 CRLF，进容器执行前必须先 `sed -i 's/\r$//' /work/scripts/docker_build_3ds.sh`。
2. **反查 3DS 崩溃地址命令**：
   ```powershell
   & "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "D:\Workspace\zato-3ds:/work" devkitpro/devkitarm:latest bash -lc "/opt/devkitpro/devkitARM/bin/arm-none-eabi-addr2line -e /work/dist/zato-3ds.elf -f -C -i <PC> <LR>"
   ```
3. **ftpd 推机避坑**：
   - 新大三 Wi-Fi 传输 120 MB 文件约需 2–3 分钟，曾发生 `WinError 10053` 中途断连导致产生 44.88 MiB 残缺包、FBI 安装报 `0xD8A08012 (Invalid state)`。
   - `scripts/ftp_deploy.py` 已修复为：16 KB 分块 + 先传 `.part` + 校验远端字节数与本地完全一致后原子 `rename` 为目标文件名。
   - 推机命令：
     ```powershell
     python scripts/ftp_deploy.py --host 10.125.19.40 --port 5000 --put dist/zato-3ds.cia /cias/zato-3ds.cia
     ```
   - 拉取实机日志命令：
     ```powershell
     python scripts/ftp_deploy.py --host 10.125.19.40 --port 5000 --get-log /3ds/zato-3ds/audit_log.txt dist/audit_log.txt
     ```

---

## 4. 给接手者的建议执行路线（按顺序执行，切勿跳步）

1. **第 1 步（先在 PC 模拟器 / HBL 隔离验证引擎本体，10 分钟）**：
   - 先用 PC 模拟器（Azahar / Citra）直接加载 `dist/zato-3ds.3dsx` 或把 `dist/zato-3ds.3dsx` 推至新大三 `/3ds/zato-3ds/` 从 Homebrew Launcher 启动，彻底分离「C++ 引擎代码问题」和「CIA RSF 打包权限问题」。
   - 同时确认新大三 SD 卡上存在 `sdmc:/3ds/dspfirm.cdc`（若无，用 Rosalina Menu -> Miscellaneous options -> Dump DSP firmware 导出一次）。
2. **第 2 步（替换标准 RSF 并验证 v1.3 CIA 真机启动）**：
   - 用成熟开源 3DS Homebrew CIA 的标准 `.rsf` 替换 `assets_native/zato.rsf`（移除 `FsMountNand`，保留 `MemoryMapping: 1ff00000-1ff7ffff`、`CpuSpeed: 804MHz`、`EnableL2Cache: true`、`SystemModeExt: 124MB`、`Logo: Nintendo`）。
   - 推机安装 `zato-3ds.cia`，确认不再触发任何 Arm11 异常，拉回 `audit_log.txt` 确认帧率与 `audio_underruns=0`。
3. **第 3 步（模拟器 + 真机目视打磨画面、字体、演出与 UI）**：
   - 核查宽屏（800x240）与 3D 模式（400x240）下背景、立绘、对话框、文字的真实观感；修正立绘缩放与位置。
   - 打包内置精简中文 `.bcfnt` 字体到 `romfs:/`，彻底摆脱对主机系统区域字库的依赖。
   - 补齐标题主菜单、`OP_WITH_TRANS`（淡入淡出/震屏）、BGM 淡入淡出，接入原版 `gui/` 对话框与按钮贴图。
4. **第 4 步（制作真 3D 旋转 `.cgfx` 首页 Banner）**：
   - 制作多图层立体 `.cgfx` 模型 + `CANM` 旋转/浮动动画，用 `bannertool makebanner -ci` 重新打包 `banner.bnr`，实现《火焰纹章 if》级别首页停留体验。
5. **第 5 步（全量中文译文注入）**：
   - 使用 `tools/translate_zh.py` 补齐全部 `11,951` 句高质量中文译文，校验后重跑 `script_compiler.py` 与打包脚本交付最终版。
