# Z.A.T.O. // 3DS v2.0 架构决策与重构总纲（唯一真相源）

> **文档状态**：终审定稿封板（v2.0 Architecture Constitution & Execution Master Plan — UI 细项已通过 1:1 真实素材预览验证并拍板）  
> **生效日期**：2026-12-08  
> **替代文档**：原 `docs/01`–`03` 已归档至 [`docs/archive/v1/`](archive/v1/README.md)，即日起不再作为开发或发布依据。  
> **核心铁律**：本文档为 v2.0 重构的**唯一架构真相源**；凡涉及构建指标、体积、帧率与覆盖率的对外宣称，一律由 CI 机器生成的 `build_metrics.json` 驱动，**严禁手写拍脑袋数字或“纸面完成”**。

---

## 一、初版（v1.x）法医级复盘：为什么硬核工程看起来像“AI 许愿劣质移植”

### 1.1 真实投入 vs 外部观感的致命倒挂

经过全仓只读法医审计，初版并非“空壳移植”，仓库内已经沉淀了扎实的底层工程资产——但被 **2 个开场即爆的 P0 交互车祸 + 老 3DS 拦截锁 + 浓烈 AI 调试面板风 UI + 失真文档** 彻底掩盖：

| 维度 | 仓库真实工程底子（已实证） | 玩家/吧友第一分钟实际看到的体验 | 倒挂根因 |
| :--- | :--- | :--- | :--- |
| **原生引擎** | **6,136 行**零 Ren'Py 依赖的 C++17 原生引擎（17 文件）+ **5,554 行**离线工具链（总计 **11,690 行**原创代码） | 被贴吧评价为“线性视觉小说较好移植，但开局无声、点 Start 没字、点 Settings 进游戏” | 底层写得硬，顶层状态机与音频容错没封死 |
| **全系兼容** | `zato.rsf` 已保留 `SystemMode: 64MB` 兜底，核心硬件能力具备全系改造条件 | 图一：老 3DS 在 HOME 菜单直接弹窗 **“New 3DS 专用软件，无法使用”** | `docker_build_3ds.sh:101` SMDH 误加 `-f ...,new3ds`；另缺老机运行时内存/CPU 分档 |
| **音频系统** | 81/81 首音频无损压制校验通过（`112.60 MB` 24kHz IMA-ADPCM，0 缺失） | 图二反馈 1：**没有音乐和音效** | `audio_engine.cpp:288` 仅调 `ndspInit()`，缺 `sdmc:/3ds/dspfirm.cdc` 时静默失败无 CSND 回退、无提示，且界面谎报正在播放 |
| **开场与菜单** | 17,514 条 `.zbin` 静态字节码（12.24 B/指令），完整解析 10 章节与 13 段动画 | 图二反馈 2：**点 Start 无字幕只有空黑框且推不动；点 Settings 反而出字幕能推进** | Start 触发原作 16.5s `hard=True` 停顿且空文本仍画框；`main.cpp:628` 未按 `AppMode` 门控 `vm.update(dt)` 导致片头/标题期 VM 后台偷跑，Settings 误切进 `Game` 继承已就绪台词 |
| **中英双语** | **99.80% 全量中文译文（11,951 / 11,975 句）** + 真实 CJK 避头尾禁则（`font.cpp:15-63`） | 进标题全是英文；旧报告甚至自称“只译了 17 句” | 标题屏四处硬编码 `EN_ONLY`（`renderer.cpp:884,1288,1309,1312`）；文档从未随编译产物自动更新 |
| **视觉与 UI** | 原作 `raw_steam_assets/gui/` 拥有 **81 张**极具辨识度的苏联模拟噪点/胶片美学资产 | 下屏是暗黑蓝灰 3×3 卡片 + 红边线 + 常驻 `EN/ZH 60 FPS` 和原始 `.wav` 路径；宣传图呈 Tailwind SaaS 四卡片风 | 仅加载 10/81（**12.3%**）原作 UI 资产；160×26 按钮硬拉成 96×44（**宽高比 6.15→2.18 压扁至 35.5%**）；标题 logo 与菜单重叠 **34px** |
| **宽屏与 3D** | 真实 2:1 宽屏字形光栅化 + 3 层雪花视差 + 8 秒 3D CGFX 动态 Banner | 宽屏底图只是 400px 放大插值；不推滑块无从感知 3D；Banner 文档与代码自相矛盾 | 纹理烘焙上限锁死 400×240；缺 4 层立体景深引导与实机对比证据链 |

### 1.2 v1.0 架构治理失效复盘（v2.0 必须根治的 4 类系统病）

1. **许愿式文档与事实脱节**：旧 `docs/02` 仅 70 行，宣称 `*.bcfnt`、`*.adp`、`单帧 < 8ms`、`极光雪夜 3 秒 Banner`、`字号设置` 与实机代码完全对不上；`docs/03` 在 `dist/crash_dump_00000003.dmp` 尚在的情况下宣称“零崩溃”，称 Banner 277KB 而构建脚本门禁上限 262,144B。
2. **单源配置裂脑**：`assets_native/zato.rsf` 与 `tools/banner_assets.py` 各维护一份 RSF 模板；`pack_cia_win.py` 只校验优先级 48，既不校验 SMDH `new3ds` 标志也不校验 RomFS 目录联接是否真实打包进 `snd/`。
3. **静默吞错掩盖现场**：`ndspInit()` 失败静默返回、`string_table.cpp` 截断返回 `true`、`subtitle_dock` / `lang_mode` 读档不做枚举范围校验、旧 3DS 线性堆分配失败整套音频静音。
4. **工程视角压倒艺术视角**：开发者把调试抬头（`60 FPS`、原始 `romfs:/snd/...wav` 路径、9 宫格热键速查表）直接当成玩家主界面，彻底破坏《Z.A.T.O.》冷峻、寂静、苏联无线电档案般的文艺氛围。

---

## 二、核心架构决策记录（ADR-001 至 ADR-010）

> 以下 10 项架构决策已通过 3 轮深度评审逐项锁定，构成 v2.0 不可违背的工程宪法。

### ADR-001：单包全系列 6 机种自适应分级（New 3DS Enhanced 官方规范）

- **背景与实证**：图一老 3DS 拒启直接源于 `scripts/docker_build_3ds.sh:101` 的 `bannertool makesmdh -f ...,new3ds`。3DS 系统支持“New 3DS 增强型”单包机制（同官方《任天堂明星大乱斗》《怪物猎人 4G》），无需维护双包即可兼顾全系列 6 机种与新机满血性能。
- **决策**：
  1. **解除 SMDH 独占锁**：从 `scripts/docker_build_3ds.sh:101` 删除 `new3ds` 标志，保留 `visible,allow3d,savedata,recordusage`。
  2. **RSF 统一单源**：消除 `tools/banner_assets.py` 的重复 RSF 生成（改为唯一真源 `assets_native/zato.rsf`）。保持 `SystemMode: 64MB`（老 3DS/2DS 免重启快速启动基线）+ `SystemModeExt: 124MB` + `CpuSpeed: 804MHz` + `EnableL2Cache: true` + `Priority: 16`（ExHeader 实得 48）。
  3. **运行时硬件画像（`HardwareProfile`）**：启动期调用 `APT_CheckNew3DS(&is_n3ds)` 与 `CFGU_GetSystemModel(&model)` 构建不可变硬件画像：
     - **仅 New 3DS/XL/New 2DS XL** 调用 `osSetSpeedupEnable(true)`，并启用 High Tier 预算；
     - **Old 3DS / Old 3DS XL / Old 2DS** 启用 Compact Tier 预算（收紧纹理缓存、粒子数、启用 `libjpeg` 1/2 IDCT 视频快解）；
     - **宽屏支持矩阵修正**：`gfxSetWide(true)`（800×240）支持 **除 Old 2DS (`CFG_MODEL_2DS`) 外的全部 5 款机种**（含 Old 3DS、Old 3DS XL、New 3DS、New 3DS XL、New 2DS XL）；
     - **裸眼 3D 支持矩阵**：仅 Old 3DS/XL、New 3DS/XL 响应 3D 滑块；Old 2DS 与 New 2DS XL (`CFG_MODEL_N2DSXL`) 锁定 2D 输出；
     - **无 ZL/ZR 机型输入兜底**：Old 3DS/XL/2DS 上，快存/快读通过下屏常驻极简单行图标坞 + 菜单快捷项提供 100% 等价入口。
- **拒绝方案**：双包分离发行（增加维护与分发混乱）；老 3DS 直接阉割片头视频（损害叙事完整度）。

### ADR-002：零静音双后端音频架构（NDSP 主通道 + CSND 原生自动回退）

- **背景与实证**：libctru 的 `ndspInit()` 无论在 `.3dsx` 还是 `.cia` 下均强依赖 `sdmc:/3ds/dspfirm.cdc`，未导出 DSP 的实机必定静音。`audio_engine.cpp:287-321` 失败后静默返回，且 `assets_native/zato.rsf:51-59` 未声明 `csnd:SND` 服务权限。
- **决策**：
  1. **抽象 `IAudioBackend` 双驱动**：
     - **Primary — `NdspBackend`**：启动先尝试 `ndspInit()`，支持多声道混音、平滑硬件滤波与独立淡入淡出。
     - **Fallback — `CsndBackend`**：若 `ndspInit()` 失败（通常因缺 `dspfirm.cdc`），**自动无缝切换至 `csndInit()`**，复用同一套 24kHz IMA-ADPCM→PCM16 软解流式双缓冲（`GSPGPU_FlushDataCache` + `csndPlaySound` 线性内存 DMA 通道：BGM 占用双声道、SFX 占用 2 声道、视频占用独立通道），实现 **0 外部文件依赖、开箱即响**。
  2. **补齐 RSF 权限**：在 `assets_native/zato.rsf` 的 `ServiceAccessControl` 增加 `- csnd:SND`，并在 `SystemControlInfo.Dependency` 增加 `csnd: 0x0004013000002702L`。
  3. **线性堆分级降级**：若老 3DS 线性堆紧张，`linearAlloc` 优先保障 BGM 128 KiB 双缓冲，SFX 槽位由 4 槽（1 MiB）动态降级为 2 槽（512 KiB）或 1 槽（256 KiB），**绝不因 SFX 槽位不足而全盘关闭音频**。
  4. **禁止谎报与显性引导**：`ScriptVM` 仅在后端实际播放成功时记录 `active_bgm`；设置页清晰标注当前后端（`DSP 音频` / `系统兼容音频 (CSND)`），使用 CSND 时提供一句极克制提示（“通过 Rosalina 导出 DSP 固件可获得更佳混音品质”）；仅当双后端均失败时在标题左下给出非阻塞诊断提示。
  5. **消除打包联接隐患**：`scripts/pack_cia_win.py:57-62` 废除脆弱的 `cmd /c mklink /J`，改为稳健 staging 或直接指向 RomFS 源树，并在打包后对 CIA 内 RomFS 树执行强制断言（验证 `snd/*.wav` 81 首全部存在且字节非零）。
- **拒绝方案**：仅弹提示逼用户手动导出 DSP（普通玩家直接当坏包删掉）；立即替换 OpenDSP（引入未验证第三方库与编译风险，保留作远期备选）。

### ADR-003：严格 `AppMode` 状态机隔离与开场叙事重设计

- **背景与实证**：`main.cpp:628` 在 Splash / Movie / Title 阶段仍每帧调用 `vm.update(dt)`，而 Start 触发 16.5s 硬暂停（`script.rpyc:63-72`）且空文本仍画对话框，Settings 误切进 `AppMode::Game` 不调用 `restart()`，最终酿成“点 Start 假死无字、点 Settings 进游戏有字”的严重事故。
- **决策**：
  1. **状态机铁律**：`vm.update(dt)` **仅允许在 `AppMode::Game && !st.show_menu && !st.show_backlog` 状态下执行**；Splash / LanguageSetup / IntroMovie / Title / Gallery / Credits 阶段彻底冻结剧本时钟。
  2. **独立覆盖层解耦**：启用并接通 `AppMode::Title` 专属的 `TitleSettingsOverlay` 与 `TitleLoadOverlay`（复活 `renderer.cpp:1298` 死字段），在标题页打开 Settings / Load 关闭后 **100% 回到 `AppMode::Title`**，永不泄漏至 `AppMode::Game`。
  3. **空对话框自动隐匿**：`drawTextBox()` 在 `text_en.empty() && text_zh.empty() && speaker.empty()` 时**严禁绘制空对话框底板与边框**，仅在有实际可见文本或 NVL 行时淡入。
  4. **16.5s 硬暂停的掌机礼仪改造**：默认 100% 忠实还原原作前奏节奏（3s 黑场停顿 + 音乐淡入 + 13.5s 氛围静默）；但玩家若在 `hard=True` 长停顿（>2s）期间按下 `A` 或点击屏幕，**右下角浮现极克制胶片小字提示**（`[A] 跳过前奏等待 / Skip intro wait`），再次按下 `A` 或 `Start` 允许提前步进到第一句台词——既守住原作氛围，又彻底杜绝“以为卡死”的误判。
  5. **100% 译文闭环与首屏双语直出**：
     - 补齐 `translations/zh_cn.json` 剩余 **24 条**未译文本，达成 **11,975 / 11,975（100.00%）**；
     - 彻底移除 `renderer.cpp:884,1288,1309,1312` 对标题屏的 `EN_ONLY` 硬编码，全部 85+ 条 UI 文案遵循当前语言设置；
     - **首次启动（无 `config.bin`）**：在 Splash 后插入一屏极简、苏联档案风格的 **语言初选屏**（`中文 / 中英双语 / English`，高亮预览 1 句双语样例并标明 `L 键随时零延迟切换`），选定即持久化，彻底把双语核心竞争力摆在开机第 1 秒。

### ADR-004：彻底去“AI 味”——原作苏联模拟噪点美学与第一方双屏规范

- **背景与实证**：当前 UI 的强烈 AI 味来自五重暴击：① 暗黑蓝灰卡片 + 顶部 2px 亮红条的 3×3 九宫格仪表盘；② 常驻 `EN/ZH 60 FPS` 与 `romfs:/snd/ambi9_mp3.wav` 调试抬头；③ 81 张原作 `raw_steam_assets/gui/` 资产仅用 12.3%；④ 160×26 按钮图被压扁到 96×44（比例失真至 35.5%）；⑤ 标题下屏 logo（底边 y=130）与菜单前两行（起点 y=96）重叠 34px。
- **决策**：
  1. **清零调试器外观**：永久删除全局常驻 Header 的 `60 FPS` 帧率计、BGM 原始文件路径与暗黑红条九宫格卡片。工程实时遥测全部迁入**隐藏工程诊断页**（设置页底部“系统诊断”入口）。
  2. **严格视觉资产利用率与九宫格（9-Slice）引擎**：
     - 在 `renderer.cpp` 实现通用 `drawNineSlice()` 渲染原语，严禁对任何带边框/圆角/纹样的 UI 贴图做非等比拉伸（最大纵横比偏差锁定 `≤ ±5%`）。
     - 全面接管原作 `raw_steam_assets/gui/` 资产体系：`main_menu.png`、`game_menu.png`（黑白噪点对称纹样）、`textbox.png` / `textboxcg.png`、`namebox.png`、`frame.png`、`nvl.png`、`notify.png`、`overlay/confirm.png`、`button/slot_*`、`button/choice_*`、`button/check_*`、`button/radio_*`、`slider/*`、`scrollbar/*`。
  3. **下屏叙事化重构（默认档案副屏 + 可选去 AI 化快捷面板 + 纯净阅读器）**：
     - **默认态（方案 A）——苏联 CRT 档案副屏**：以低对比度原作 `game_menu.png` 噪点暗纹为底，中央复古 CRT 细线档案框嵌入经亮度抠底的原作章节印章（`ep1.png`–`ep3.png`）、章节进度细条与低调语种微标；底部仅留 **1 条高度 34px、与画面浑然一体的极简胶片功能坞**（`语言[L]` / `下屏阅[SEL]` / `快存` / `快读` / `回顾[X]` / `菜单[STA]`），既彻底消灭九宫格 AI 味，又完美补全老 3DS 无 ZL/ZR 的快捷操作。
     - **设置可选态——去 AI 化「快捷面板（Classic Grid）」**：满足偏好单触全部高频动作的老玩家，可在 Settings 中手动切换；彻底移除原版暗黑蓝灰卡片、2px 亮红顶条、常驻 FPS/路径调试栏与按钮压扁变形，改为**暗纹通透底 + 暖琥珀金/纸灰细线格 + 显著提亮副标题小字对比度**，与全站苏联胶片气质完全统一。
     - **阅读态（`Select` 一键切换）——纯净双屏阅读器**：上屏 100% 无框全画幅纯享 CG 与裸眼 3D，下屏转为纯黑极简档案纸排版区（支持完整 CJK 避头尾、双语分层色阶、顶部 18px 极淡进度细线与底部最小 5 键快捷栏）。
  4. **全局协作强调色与离线贴图预处理铁律**：
     - 经实测原作 `slot_hover_background.png` 确认，全局采用 **淡暖琥珀金 `#E8D47A` 与苏联暗红 `#9E2A2B` 协作体系**（琥珀金主掌焦点高亮/边框/进度指示；暗红克制协作用于危险确认、错误警示与少量胶片印章点缀，严禁铺满卡片色块）。
     - 离线烘焙 `tex_baker.py` 新增两项经预览实证的预处理：`ep1/ep2/ep3/zatotitle.png` 做 **亮度抠底（Luminance-to-Alpha）** 消除纯黑底方块；`slot_idle/slot_hover_background.png` 做 **边缘连通泛洪去白边**，裁掉外圈白边同时 100% 保留内部锐利 `NO SIGNAL` 白字。
  5. **标题屏构图修正**：上屏严格呈现 `main_menu.png`（配合 ADR-007 3D 分层），下屏重新建立无重叠栅格（亮度抠底 `zatotitle.png` 标志区 `y: 12–62`，1px 细分割线 `y: 70`，菜单列表区 `y: 80–212`，底部极简语言/版本提示 `y: 222–236`，**0px 重叠**）。

### ADR-005：真 800×240 宽屏美术升级与字库内存减半

- **背景与实证**：全部 513 张 `.t3x` 纹理仅占 **6.47 MB**，而 `font/` 因烘焙 6 档 CJK + 3 档宽屏字号高达 **9 页 1024² A8 = 9.0 MiB 常驻内存**（对老 3DS 64MB 构成核心压力）；同时 400×240 底图在 800×240 宽屏下只是插值放大，让“800×240 宽屏”沦为伪高清。
- **决策**：
  1. **真 800×240 宽屏美术烘焙**：`tools/tex_baker.py` 对所有 16:9 全屏背景与 CG 源图（`1280×720`）按 **800×240 物理像素（2:1 横向采样）** 烘焙 ETC1（4 bpp），体积增量仅约 **+6–7 MB**；在 800×240 宽屏模式下实现 1:1 物理子像素锐利直出，在 400×240（3D / Old 2DS）模式下由 PICA200 硬件双线性滤波下采样（等效 2× 横向超采样抗锯齿，画质反而优于原 400px 烘焙！）。
  2. **字库瘦身减半（9.0 MiB → ≤ 4.0 MiB）**：重构 `tools/font_baker.py`，彻底裁剪几乎不用的 CJK 20/24/28px 超大字号，收敛为 **3 档精准字号体系**：
     - `Small (12px)`：UI 标注 / 副屏压印 / 双语次行（含 24×12 宽屏档）
     - `Medium (14px)`：默认正文 / 对话框主行（含 28×14 宽屏档）
     - `Large (16px)`：大字正文 / 标题与章节名（含 32×16 宽屏档）
     - 拉丁/西里尔小字符集保留 `20px` 用于英文复古大标题（占地极小）。
     - 实测页数可从 **9 页压至 4 页（≤ 4.0 MiB）**，直接为老 3DS 释放 **5.0 MiB+ 宝贵内存**，且缩减的 ~6 MB RomFS 体积恰好与真 800×240 宽屏贴图增量相互抵消，**总 CIA 体积维持 ~135–142 MB 不膨胀**！
  3. **兑现字号设置**：在 Settings 页正式实装 `文字大小（标准 14px / 大字 16px）`，并确保双语与单语行距动态适配无截断。
  4. **音频编码保持 IMA-ADPCM**：保留 24kHz 4-bit IMA-ADPCM 以确保老 3DS 268MHz + CSND 后端近乎零 CPU 解码开销。

### ADR-006：单文件双档片头视频解码（`libjpeg` 原生 1/2 IDCT）

- **背景与实证**：58 秒片头（`12.25 MB`，400×240@20fps baseline JPEG）在 804MHz New 3DS 上帧耗 23.9–33.4ms；若在 268MHz Old 3DS 上全分辨率软解将跌至 ~14fps 并导致音画撕裂；且 `video_player.cpp:196` 在验证 WAV 打开前就提前 `stopMusic(0)`。
- **决策**：
  1. **零体积增量双档解码**：保持单份 400×240 视频文件不变。
     - **New 3DS Tier**：保持 `scale_num=1, scale_denom=1` 全解 400×240，优化 RGB→RGBA 像素上传与 DMA 传输路径，稳守 20fps 音画严格同步；
     - **Old 3DS Tier**：初始化 `jpeg_decompress_struct` 时启用 `libjpeg` 原生硬件级缩放 **`cinfo.scale_num = 1; cinfo.scale_denom = 2;`**，直接跳过 3/4 IDCT 运算输出 `200×120` 纹理，再交由 PICA200 GPU 硬件双线性全屏拉伸至 `400×240`，**软解提速 3–4 倍、零额外包体体积**。
  2. **音频时钟主控丢帧**：以播放音频采样计数为唯一主时钟（Master Clock），若单帧解码落后于音频时钟 > 1 帧周期，自动跳过该视频帧解码直追最新关键帧，确保音画永不脱节。
  3. **双后端视频音轨 + 防误杀 BGM**：视频音轨同样经由 `IAudioBackend`（支持 NDSP 与 CSND 回退）；且先校验视频文件与 WAV 音轨均可打开后再调用 `stopMusic(0)`，修复 `video_player.cpp:196` 隐患。

### ADR-007：4 层可调裸眼 3D 视差系统与 3D 首页 Banner 精修

- **背景与实证**：v1.x 的 3D 视差仅在游戏正片中呈固定 3 层（3.5 / 0.5 / -2.5），标题与画廊为纯平面，玩家难以第一时间感知立体层次；且旧文档宣称的 3 秒 Banner 与实际 8 秒 `build_3d_banner.py` 不符。
- **决策**：
  1. **4 层真实景深管线（带防重影安全范围）**：
     - `Layer 0（远景深度 +3.5px × strength）`：背景 / CG 底图（水平留边裁切缓冲防止眼移露黑边）
     - `Layer 1（中景深度 +0.6px × strength）`：角色立绘与 `show text` 叠加层
     - `Layer 2（前景氛围深度 -1.2px × strength）`：雪花粒子前中后三纵深分布 + 极轻微胶片暗角
     - `Layer 3（UI 悬浮微凸 -2.2px × strength）`：上屏文本框与名牌（开启下屏阅读模式时自动退场）
  2. **3 档景深强度可调**：Settings 新增 `3D 立体景深（柔和 0.6× / 标准 1.0× / 深邃 1.35×）`，在保护眼部舒适度的同时让喜欢强立体的 3DS 玩家获得惊艳纵深。
  3. **首屏与画廊立体延伸**：
     - **标题屏（`AppMode::Title`）**：将 `main_menu.png` 的右侧人物层、左侧黑白噪点竖栏与细白分割线拆分为 2–3 层真实立体视差，玩家在标题推上 3D 滑块即刻获得第一方级别的立体冲击；
     - **画廊（`AppMode::Gallery`）**：CG 预览同步响应 3D 滑块，提供轻微景深框与雪景氛围层。
  4. **3D CGFX Banner 精修**：校准 `tools/build_3d_banner.py` 的立体眼距与灯光对比度，严守 `≤ 262,144 B`（256 KiB）HOME 菜单安全红线，并在新/老 3DS 实机（或双模）核验开 3D 时的边缘无闪烁无裁切。

### ADR-008：存档 v3 强契约与全仓 23 项隐形 Bug 根治

- **背景与实证**：审计共揪出 **23 项** P0–P2 缺陷（见第六章总账），其中包括 `subtitle_dock` / `lang_mode` 未做范围校验导致隐形“无字幕”、`screen_mode` 读档从未应用、v2 存档无 CRC 校验、`font.cpp:144` 越界写、`backlog` 无界滚空等。
- **决策**：
  1. **存档格式升级至 v3**：头部新增 `uint32_t crc32` 与 `uint32_t payload_size`；读档时强制校验 `magic == 'ZATO'`、CRC32、枚举范围（`lang_mode <= 2`、`subtitle_dock <= 1`、`bottom_style <= 1`、`screen_mode <= 2`、`depth_level <= 2`、`font_size <= 1`）及 `pc < instruction_count`。向下兼容只读迁移 v2 存档，遇坏档标记为“已损坏”并拒绝加载崩溃。
  2. **配置启动即同步**：启动加载 `config.bin` 后立即将 `screen_mode`、`lang_mode`、`subtitle_dock`、`bottom_style`、`font_size`、`depth_level`、`bgm_vol`、`sfx_vol` 完整下发至 `Renderer` 与 `AudioEngine`，根治 `script_vm.cpp:302` 重启失效 Bug。
  3. **补齐完整 Ren'Py 演出复核**：逐一核验 `OP_WITH_TRANS`（`Dissolve` / `Fade` / `Punch` / `Slide` / `Push`）、`OP_SCENE` 黑白场 alpha 过渡、`AudioEngine` 真实线性/指数淡入淡出（消除 `/*fade_ms*/` 空实现隐患）、`NVL` 排版与 `DATE_SHOW` 动画。

### ADR-009：自动化量化账本（`build_metrics.json`）与去 AI 味实证发布体系

- **背景与实证**：初版最痛的教训是“工程做得很苦，但没量化证据链，宣传图反而像 AI 随便画的卡片”。
- **决策**：
  1. **单一事实生成链**：新增 `tools/emit_metrics.py`，每次完整构建后自动扫描源码、`_compile_report.json`、`_audio_audit.json`、`font.bin`、CIA/3DSX/Banner 字节与实机/模拟器导出的 `audit_log.txt`（含 P50/P95/P99 帧时间、预读命中率、音频后端与欠载数），产出带 `git_sha` 与时间戳的 `dist/build_metrics.json`，并由脚本自动刷新 README 与发布报告中的量化表格，**禁止手填任何数据**。
  2. **游戏内隐藏工程诊断页**：在 Settings 最底项提供 `系统与引擎信息 / Engine Diagnostics`（不污染正常游玩），一屏展示：主机型号与 CPU 档位、当前渲染分辨率（800×240 真宽屏 / 400×240 3D）、音频后端（NDSP / CSND）与欠载计数、线性堆与纹理缓存命中率、帧时间 P50/P95、字库页数与译文覆盖率。既是排错神器，也是随时可拍屏自证硬核实力的“技术身份证”。
  3. **彻底重做对外视觉与实证包**：
     - 废除当前白底圆角四卡片 SaaS 风 `release/zato-3ds-promo.png`；
     - 新宣传主图采用 **纯正原作黑白噪点胶片构图 + 3DS 真机实拍特写**；
     - 配套发布 **四件套硬核实证**：① 老 3DS / 老 2DS / 新 3DS 实机（或双模）点亮对照表；② 800×240 真宽屏微距锐度 vs 400p 对比图；③ 3D CGFX 旋转首页 Banner 录屏 GIF + 4 层裸眼 3D 视差原理图；④ 零 Ren'Py 自研 C++17 引擎量化账本（代码量/字节码密度/内存水位/启动耗时/0 缺失资产）。

### ADR-010：四重铁门禁与防回归治理

- **决策**：任何 v2.0 候选发布包必须 100% 闯过以下四道硬门禁（任一失败直接阻断发布）：
  1. **Gate 1 — 构建与二进制字节门禁（CI 自动）**：`pack_cia_win.py` 扩展校验：① ExHeader `MainThreadPriority == 48` + `SystemMode == 64MB` + `SystemModeExt == 124MB` + 含 `csnd:SND` 与 DSP/GPU 必要能力位；② SMDH `ApplicationSettings.Flags & 0x1000 == 0`（**硬断言无 `new3ds` 独占锁**）；③ ExeFS `banner <= 262,144 B`；④ 解包核查 CIA 内 RomFS 真实存在 `script.zbin`、`font/font.bin`、`snd/` 全部 81 首音频、`tex/` 全部 505+ 纹理，0 缺失；⑤ 译文覆盖率 `== 100.00%`。
  2. **Gate 2 — PC 侧无头 VM 压测门禁（CI 自动）**：新增轻量 PC 编译目标（复用 `script_vm.cpp` / `string_table.cpp` 核心逻辑 + Stub 音频/渲染），**干跑全部 17,514 条指令从 PC=0 到 `END_GAME`**，验证 0 越界、0 死循环、所有 10 章节与 46 画廊入口可达、存档 v3 读写/CRC 篡改/非法枚举全覆盖通过。
  3. **Gate 3 — Azahar 模拟器双模视觉与音频回退回归**：分别在 Azahar **New 3DS 模式**与 **Old 3DS 模式（且刻意移除 `dspfirm.cdc` 强测 CSND 回退！）** 跑通「启动→选语言→Title→Settings→返回 Title→Start→开场停顿跳过→推进对话→切双语/下屏阅读→快存/快读→Backlog→Gallery」，留存自动化截图人工复核 0 重叠、0 拉伸、0 乱码、CSND 正常发声。
  4. **Gate 4 — 真机封板门禁**：手头 New 3DS（`10.125.19.40:5000`）必跑全流程 + 合盖休眠 30s 恢复 + 拉回 `audit_log.txt` 验证 0 崩溃、0 欠载与帧时间达标；发公开正式版前，通过社区老 3DS / 老 2DS 灰度测试清单确认 HOME 菜单无拦截、CSND/NDSP 正常出声、片头流畅同步与长玩无 OOM。

---

## 三、全系列 3DS/2DS 硬件分级与精确资源预算

### 3.1 六机种硬件能力与自适应策略矩阵

| 机型 | `CFGU` 型号标识 | CPU / L2 | App RAM | 800×240 真宽屏 (`gfxSetWide`) | 裸眼 3D 视差 | ZL/ZR 键 | 运行时分档 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Old 3DS** | `CFG_MODEL_3DS` (0) | 268 MHz / 无 | 64 MB | **支持**（3D 关时启用） | **支持** | 无（下屏坞补齐） | `Compact` |
| **Old 3DS XL** | `CFG_MODEL_3DSXL` (1) | 268 MHz / 无 | 64 MB | **支持**（3D 关时启用） | **支持** | 无（下屏坞补齐） | `Compact` |
| **Old 2DS** | `CFG_MODEL_2DS` (3) | 268 MHz / 无 | 64 MB | **不支持**（固定 400×240） | 不支持 | 无（下屏坞补齐） | `Compact` |
| **New 3DS** | `CFG_MODEL_N3DS` (2) | 804 MHz / 2MB | 124 MB | **支持**（3D 关时启用） | **支持** | 支持 + 下屏坞 | `Full` |
| **New 3DS XL** | `CFG_MODEL_N3DSXL` (4) | 804 MHz / 2MB | 124 MB | **支持**（3D 关时启用） | **支持** | 支持 + 下屏坞 | `Full` |
| **New 2DS XL** | `CFG_MODEL_N2DSXL` (5) | 804 MHz / 2MB | 124 MB | **支持**（物理 800×240 面板） | 不支持 | 支持 + 下屏坞 | `Full` |

### 3.2 运行时内存 / 线性堆 / VRAM 硬预算表

| 资源项 | v1.3 现状 | v2.0 `Compact`（Old 3DS 64MB） | v2.0 `Full`（New 3DS 124MB） | 说明与优化手段 |
| :--- | :--- | :--- | :--- | :--- |
| **VRAM 帧缓冲目标** | 1.10 MiB / 6 MiB | 1.10 MiB / 6 MiB | 1.10 MiB / 6 MiB | 剩余 ~4.90 MiB VRAM |
| **常驻字库图集（A8）** | **9.00 MiB**（9 页） | **≤ 4.00 MiB**（≤ 4 页） | **≤ 4.00 MiB**（≤ 4 页） | 裁剪冗余 CJK 20/24/28px，净省 **5 MiB+** |
| **常驻原作 GUI 纹理** | 1.33 MiB（8 张 RGBA8） | ≤ 2.20 MiB（全套九宫格+底纹） | ≤ 2.20 MiB | 除文字锐边保留 RGBA8 外，大底纹用 ETC1(A4) 控内存 |
| **动态场景纹理 LRU 缓存** | 40 槽（未限总字节） | **16 槽 / 上限 8.0 MiB** | **40 槽 / 上限 20.0 MiB** | 按总字节数 + 槽数双上限淘汰，防真宽屏 OOM |
| **音频线性堆（BGM+SFX）** | 1.125 MiB（失败全静音） | **0.625 MiB**（BGM 128K + 2×256K，可降 1 槽） | **1.125 MiB**（BGM 128K + 4×256K） | 分配失败分级降级，绝不整机静音 |
| **片头视频临时缓冲（退出即释放）** | 0.64 MiB | **0.26 MiB**（256×128 纹理 + 128K 音轨） | **0.64 MiB**（512×256 纹理 + 128K 音轨） | 仅在 `AppMode::IntroMovie` 生命周期内分配，播完立刻释放 |
| **脚本字节码 + 双语字符串表** | ~1.5 MiB | ~1.5 MiB | ~1.5 MiB | `script.zbin` + `strings_en/zh.zstr` 常驻零 IO 切语言 |
| **主线程/预读线程栈 + 代码段** | ~4.5 MiB | ~4.5 MiB | ~4.5 MiB | 修正 `zato.rsf` 线程亲和性/优先级调度防 Core0 饥饿 |
| **估算常驻总峰值** | ~25+ MiB（无界） | **≤ 22.0 MiB**（占 64MB 之 34%，余量 >40MB） | **≤ 36.0 MiB**（占 124MB 之 29%） | 老 3DS 64MB 拥有绝对安全水位 |

### 3.3 RomFS 与 CIA 包体预算对比

| 目录 / 产物 | v1.3 实测体积 | v2.0 目标体积 | 变化原因 |
| :--- | :--- | :--- | :--- |
| `snd/`（81 首 24kHz IMA-ADPCM） | 112.60 MB | ~112.60 MB | 维持低 CPU 开销，保障老 3DS + CSND 稳态 |
| `vid/`（58 秒片头 MJPEG） | 12.25 MB | ~12.25 MB | 单文件双档 `libjpeg` 1/2 IDCT，**0 MB 增量** |
| `tex/`（505+ 场景/立绘/GUI） | 6.47 MB | ~13.00 MB | 全屏 BG/CG 升级 **真 800×240 ETC1**（+~6.5 MB） |
| `font/`（精简 3 档字库 `.t3x` + `font.bin`） | 12.60 MB（含 PNG 未入包，实入包 ~9.5 MB） | ~4.50 MB | 砍除 20/24/28px 冗余 CJK，净省 **~5.0 MB** |
| `thumb/` + `script.zbin` + `*.zstr` | ~1.20 MB | ~1.25 MB | 补齐剩余 24 句汉化至 100.00% |
| **最终 `zato-3ds.cia`** | **139.97 MB** | **~138–143 MB** | **几乎零体积膨胀换回“真 800×240 宽屏 + 减半内存占用”** |

### 3.4 实测导向的帧时间分位数目标（取代虚假“<8ms”口号）

| 场景 | Old 3DS (`Compact`, 268MHz) 目标 | New 3DS (`Full`, 804MHz) 目标 |
| :--- | :--- | :--- |
| **常规阅读 / 对话 / UI 菜单** | 稳定 60 FPS（P95 ≤ 16.7ms；雪花粒子上限 150） | 稳定 60 FPS（P95 ≤ 12.0ms；雪花粒子上限 470） |
| **立绘/背景切换 + 4 层 3D 视差** | 30–60 FPS 无卡死（切图预读命中率 ≥ 95%，单次帧尖峰 < 40ms） | 稳定 60 FPS（切图预读命中率 ≥ 98%，无肉眼掉帧） |
| **58 秒片头视频播放** | 音画严格同步，有效帧率 ≥ 18–20 FPS（1/2 IDCT 模式） | 音画严格同步，满速 20 FPS（源帧率 20fps） |
| **合盖休眠 30s 恢复** | 音频 0 爆音/0 死锁，画面 1 帧恢复 | 音频 0 爆音/0 死锁，画面 1 帧恢复 |

---

## 四、去“AI 味”美学宪法与原作资产接入规范

### 4.1 视觉反模式黑名单（v2.0 代码审查一票否决项）

以下 8 类典型“AI 味”特征在 v2.0 中**绝对禁止出现**：
1. ❌ 3×3 暗黑蓝灰卡片 + 顶部 2px 亮红装饰条的 AI 调试面板风格（注：设置页可选的「快捷面板」模式必须完全去 AI 化——改为暗纹通透细线格 + 提亮小字对比度 + 暖琥珀金焦点）。
2. ❌ 主界面/阅读界面常驻 `60 FPS`、帧耗、BGM 原始文件路径（`romfs:/snd/...wav`）或内存数字。
3. ❌ 任何对原作纹理的非等比拉伸（例如将 `160×26` 按钮压扁到 `96×44`，纵横比畸变 > 5%）。
4. ❌ 在原作带边框贴图（`textbox.png`、`namebox.png`）外再叠加生硬的 1px 纯白/纯红代码描边。
5. ❌ 中英文硬编码混杂（如标题全英、设置半中半英、标签用 `DOCK [SEL]` / `PEEK [R]` 这类工程师缩写）。
6. ❌ 未留呼吸空间导致文字贴边、裁切、或 logo 与按钮重叠（如现版标题 34px 重叠）。
7. ❌ Splash / 过场期间让下屏毫无设计感地死黑。
8. ❌ 对外宣传图使用白底圆角 Bento 四卡片 + 小药丸标签的 SaaS 网页模板风。

### 4.2 原作视觉语言 Token（苏联模拟噪点 / 档案胶片系统）

直接提取自 `raw_steam_assets/gui/main_menu.png`、`game_menu.png`、`textbox.png` 与 `button/slot_hover_background.png`（已通过 1:1 真实素材预览工作台验证）：

- **基底色**：胶片纯黑 `#08080A`、暗房碳黑 `#111114`、档案纸灰 `#D8D6CF`（正文主色，避免刺眼纯白 `#FFFFFF`）
- **层级色**：次级译文/副标暖灰 `#B5B1A6`（确保在 3DS 物理低分屏上小字依然清晰易读，彻底修复旧版副标发灰难辨问题）、暗纹细线灰 `#3A3936`（1px 档案分割线）
- **双强调色协作体系（暖琥珀金 + 苏联暗红）**：
  - **主焦点高亮 — 原作 CRT 淡暖琥珀金 `#E8D47A`**（直接提取自原作 `slot_hover_background.png` 电视荧光边框）：用于菜单/选项焦点框、当前激活功能坞指示、章节进度条与存档选中框；
  - **克制辅助点缀 — 苏联印章暗红 `#9E2A2B`**：与琥珀金协同，仅用于危险操作确认、异常/缺固件警示、极少量章节压印/录音状态红点，**绝不铺满按钮顶条或大面积卡片色块**。
- **字体排印**：英文/西里尔沿用原作打字机风 `cour.ttf`（Courier），中文配思源黑体 Medium（`SourceHanSansCN-Medium`）并保持全套 CJK 避头尾禁则（20 避头 + 10 避尾）与统一中英文基线对齐。

### 4.3 原作 81 张 `raw_steam_assets/gui/` 接入清单（目标有效利用率 ≥ 60% 核心视觉族）

| 原作资产族 | 原始尺寸 | v2.0 烘焙规格与渲染方式 | 应用界面 |
| :--- | :--- | :--- | :--- |
| `gui/main_menu.png` + `overlay/main_menu.png` | 1280×720 | **真 800×240 ETC1** + 拆层透明遮罩支持 3D 视差 | 标题屏上屏（立体分层） |
| `gui/game_menu.png` + `overlay/game_menu.png` | 1280×720 | **320×240 ETC1** 低亮暗化底纹（保留黑白噪点对称纹样） | 下屏默认档案副屏 / 系统菜单底图 |
| `gui/textbox.png` + `gui/textboxcg.png` | 1280×233 | **九宫格切片（9-Slice）RGBA8**，严禁任意纵向拉伸 | 上屏标准对话 / CG 场景对话 |
| `gui/namebox.png` | 300×54 | **九宫格水平伸缩 RGBA8**，去掉二次代码描边 | 说话人名牌 |
| `gui/frame.png` + `overlay/confirm.png` | 600×250 / 1280×720 | **九宫格面板 RGBA8**（彻底启用现版加载却未画的 `GUI_FRAME`） | 二次确认弹窗 / 首次语言选择框 / 诊断框 |
| `gui/nvl.png` | 1280×720 | **800×240 ETC1A4** 全屏半透明遮罩 | NVL 叙事模式 |
| `gui/notify.png` + `gui/skip.png` | 922×43 | 等比裁切微标 RGBA8 | 快存成功轻提示 / 快进微标 / 跳过前奏角标 |
| `gui/button/idle_background.png` & `hover_*` | 300×33 | **三段式水平九宫格**（保持原高 24–26px，0 变形） | 标题菜单、系统菜单列表项 |
| `gui/button/slot_idle_background.png` & `hover_*` | 276×206 | **边缘连通泛洪去白边**（完整保留内部 `NO SIGNAL` 白字与暖琥珀金框），等比缩放 **94×60**（纵横比误差 <1%） | 存档/读档 2×3 CRT 磁带槽位网格 |
| `images/logo/zatotitle.png` & `ep1`–`ep3.png` | 原作黑底 | **亮度抠底（Luminance-to-Alpha）** 去除纯黑背景方块，无边浮于噪点底纹上 | 标题屏下屏标志 / 下屏档案副屏章节印章 |
| `gui/button/check_*` & `radio_*` | 18×33 | 等比绘制（12×22） | Settings 开关与单选项 |
| `gui/slider/*` & `gui/scrollbar/*` | 350×25 等 | 水平/垂直三段拉伸 | Settings 音量滑杆、Backlog 与画廊真实滚动条 |

### 4.4 逐界面双屏交互线框规范

1. **Splash（2.6s，可按任意键跳过）**
   - 上屏：原作 `mm_extra1` → `mm_extra2` 淡入淡出。
   - 下屏：不再纯黑——展示极淡原作噪点暗纹与底部一行打字机小字 `VORKUTA-5 // ARCHIVE INITIALIZING...`（随加载进场平滑淡出）。
2. **首次启动语言初选（仅无 `config.bin` 时出现一次）**
   - 上屏：柔和背景 + 一句 Z.A.T.O. 经典双语开篇预览（实时随光标切换纯英/上英下中/纯中效果）。
   - 下屏：基于 `gui/frame.png` 九宫格的居中三选项：`简体中文` / `中英双语（上英下中）` / `English`，底部注记“游戏中按 `L` 键可随时零延迟切换”。
3. **标题屏（`AppMode::Title`，支持双语与 3D 视差）**
   - 上屏：`main_menu.png` 真 800×240 宽屏 / 推 3D 滑块即现 3 层立体视差（右侧 Asya 雪地画作远景、左侧黑白噪点竖栏中景、细白界线微浮）。
   - 下屏（彻底清零 34px 重叠）：
     - `y: 12–62`：居中 `Z.A.T.O.` 标志与副标题（按当前语言显示 `我爱这世界及其万物` / `I Love the World and Everything In It`）；
     - `y: 70`：1px 档案分割线；
     - `y: 80–212`：6 项等比三段式菜单（`开始新游戏`、`继续游戏`[无存档灰显]、`读取存档`、`CG 画廊`、`系统设置`、`制作人员`），每行高 22px 间距均衡，当前焦点带左侧 3px 暗红竖标与原作 `hover_background`；
     - `y: 222–236`：极淡底栏（左侧 `[L] 语言切换`，右侧 `[X/Start+Select] 退出`；仅在双音频均失效时出现微弱音频提示）。
4. **阅读主态——上屏对话框 + 下屏苏联档案副屏（默认）**
   - 上屏：全画幅 800×240 真宽屏（或 4 层裸眼 3D），底部为九宫格 `textbox.png` + `namebox.png`（空文本完全隐藏！），双语采用“上英下中”层次色差（或按用户选择纯英/纯中）。
   - **下屏（320×240）支持 Settings 手动二选一**：
     - **默认态（方案 A：苏联 CRT 档案副屏）**：暗化后的原作 `game_menu.png` 黑白模拟噪点对称纹样（透明度 ~22%）+ 中央复古 CRT 细线档案框（含亮度抠底 `ep1.png`–`ep3.png` 章节印章、暖琥珀金章节进度细条、语种与长按 `[R]` 查译小字，**无 FPS、无 `.wav` 路径**）+ 底部 34px 单行 6 枚轻功能坞（`语言[L]` | `下屏阅[SEL]` | `快存` | `快读` | `回顾[X]` | `菜单[STA]`，焦点呈淡暖琥珀金 `#E8D47A`）。
     - **可选态（去 AI 化「快捷面板 / Classic Grid」）**：在 Settings「下屏风格」中可一键切回高效率 3×3 快捷触控网格，但彻底重塑视觉——继承原作 `game_menu.png` 低亮暗纹通透底、去掉亮红顶条与 FPS/路径抬头、显著提亮每格下方副标题小字对比度（`#B5B1A6` / 激活 `#E8D47A`）、暖琥珀金细线框与暗红微标协作。
5. **阅读副态——上屏 100% 净图 + 下屏纯净档案阅读器（`Select` 一键切换）**
   - 上屏：零 UI 遮挡纯赏 CG 与 4 层裸眼 3D。
   - 下屏：纯黑底 + 顶部 20px 极简章节/说话人名栏 + 中央 180px 大视野舒适排版区（含 CJK 避头尾与字号自适应）+ 底部 28px 极淡单行快捷条（含 `快存`、`快读`、`语言`、`切回上屏`、`菜单`——同步修复现版下屏阅读模式下缺失快存/快读的 D-13 Bug）。
6. **系统菜单 / 存档 / 设置 / Backlog / 画廊**
   - 统一采用原作 `game_menu.png` 低亮暗纹底 + `frame.png` 九宫格 + `scrollbar` / `slider` / `slot_*` 等比贴图。
   - **Settings 必含项**：语言模式、字幕位置、**下屏风格（苏联档案副屏 [默认] / 快捷面板）**、**文字大小（标准/大字）**、**3D 景深强度（柔和/标准/深邃）**、显示模式（自动 3D/宽屏 / 锁定宽屏 2D，老 2DS 自动灰显隐藏）、BGM 音量滑杆、SFX 音量滑杆、文字速度、音频引擎状态（NDSP / CSND 提示）、底部入口 **「系统诊断 / Engine Info」**。
   - **Backlog**：接入原作垂直滚动条，修正滚动上限边界（禁止滚空列表）。
   - **Gallery**：修正缩略图烘焙 `100×56` 与绘制 `100×48` 不一致导致的 14.3% 压扁问题（统一按 16:9 等比 `96×54` 2×3 网格绘制），上屏全画幅预览同步支持 3D 视差。

---

## 五、v2.0 系统架构蓝图

### 5.1 离线工具链、CI 门禁与 3DS 运行时架构

```mermaid
flowchart TD
    subgraph PC["PC 离线编译与自动化量化管线 (tools/ + scripts/)"]
        RAW["Steam 正版资产 (raw_steam_assets/)"] --> RPYC["rpyc_extract + script_compiler"]
        RAW --> TEXB["tex_baker (BG/CG 真 800x240 ETC1 + 原作 GUI 九宫格)"]
        RAW --> AUDB["audio_baker (81 首 24kHz IMA-ADPCM + 波形审计)"]
        RAW --> FONTB["font_baker (3 档精简 CJK + 真 2:1 宽屏 <=4MiB)"]
        RAW --> VIDB["video_baker (单份 400x240 MJPEG)"]
        TRANS["zh_cn.json (100% 11975/11975 译文)"] --> RPYC
        RPYC --> ROMFS["Clean RomFS Staging (无 NTFS Junction)"]
        TEXB --> ROMFS
        AUDB --> ROMFS
        FONTB --> ROMFS
        VIDB --> ROMFS
        ROMFS --> PACK["makerom + bannertool (SMDH new3ds=0, RSF 64M+124M+CSND)"]
        PACK --> GATE1["Gate 1: 二进制字节门禁 (ExHeader/SMDH/Banner/RomFS)"]
        RPYC --> GATE2["Gate 2: PC 无头 VM 全 17514 指令压测"]
        GATE1 --> METRICS["emit_metrics.py -> build_metrics.json 自动同步文档"]
    end

    subgraph N3DS["3DS 原生引擎 (source_engine/, C++17 + libctru + Citro2D/3D)"]
        BOOT["启动探测: HardwareProfile (APT_CheckNew3DS + CFGU_GetSystemModel)"] --> TIER["动态预算分档 (Compact Old3DS vs Full New3DS)"]
        BOOT --> AUDIO["IAudioBackend: NDSP 优先 -> CSND 原生自动回退"]
        BOOT --> FSM["严格 AppMode 状态机 (仅 Game 活跃态驱动 VM)"]
        FSM --> RENDER["Citro2D/3D 渲染管线 (800x240 真宽屏 / 4 层可调 3D / 9-Slice GUI)"]
        FSM --> VID["VideoPlayer (New3DS 全解 / Old3DS libjpeg 1/2 IDCT)"]
        FSM --> SAVE["Save v3 (CRC32 + 枚举校验 + v2 只读迁移)"]
    end
```

### 5.2 严格 `AppMode` 状态机（彻底消灭 Start/Settings 串台）

```mermaid
stateDiagram-v2
    [*] --> Splash: 启动加载与 HardwareProfile 初始化
    Splash --> FirstLangSetup: 无 config.bin
    Splash --> IntroMovie: 已有 config.bin
    FirstLangSetup --> IntroMovie: 选定语言并持久化
    IntroMovie --> Title: 播完或按键跳过 (播完释放视频缓冲)
    Title --> TitleSettingsOverlay: 点击 Settings (VM 保持冻结)
    TitleSettingsOverlay --> Title: 关闭设置 (绝不进入 Game)
    Title --> TitleLoadOverlay: 点击 Load (VM 保持冻结)
    TitleLoadOverlay --> Title: 取消返回
    TitleLoadOverlay --> Game: 校验存档 v3 成功并载入
    Title --> Gallery: 点击画廊 (支持 3D 预览)
    Gallery --> Title: 返回标题
    Title --> Credits: 点击制作人员
    Credits --> Title: 返回标题
    Title --> Game: 点击 Start (vm.restart + 空框自动隐藏 + 长停顿可跳过)
    Title --> Game: 点击 Continue (载入最新有效存档 v3)
    Game --> GameMenuOverlay: 按 Start / 点菜单 (冻结 VM 时钟)
    GameMenuOverlay --> Game: 返回阅读
    GameMenuOverlay --> Title: 确认返回标题 (重置运行态)
    Game --> BacklogOverlay: 按 X / 点回顾 (冻结 VM 时钟)
    BacklogOverlay --> Game: 返回阅读
```

---

## 六、全仓 23 项已知与隐形 Bug 清零总账

> 以下全部 23 项均经代码行号实证，每一项均已绑定责任 Stage 与自动化/回归验证点，v2.0 封板前必须 **100% 闭环清零**。

| ID | 级别 | 缺陷描述 | 精确代码/配置锚点 | v2.0 根治方案 | 归属 Stage |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **B-01** | **P0** | 老 3DS/2DS 拒启（提示 New 3DS 专用软件） | `scripts/docker_build_3ds.sh:101` | 删除 SMDH `-f ...,new3ds`，CI 字节门禁强断言 `flags & 0x1000 == 0` | Stage 0 |
| **B-02** | **P0** | 缺 `dspfirm.cdc` 静默全静音 | `audio_engine.cpp:288-290`; `main.cpp:162-166`; `zato.rsf:51-59` | RSF 补 `csnd:SND` 权限与依赖；实现 NDSP→CSND 无缝自动回退与状态显示 | Stage 0 |
| **B-03** | **P0** | Start 后 16.5s 死寂空对话框且按 A 无效 | `script_vm.cpp:495,929-933,981-984`; `renderer.cpp:714-756` | 空文本严禁画黑框；长 `hard` 停顿按 A/触屏出角标提示并允许手动跳过 | Stage 0 |
| **B-04** | **P0** | `vm.update(dt)` 未按 `AppMode` 门控 + Settings 误切 `Game` | `main.cpp:332-339,628`; `renderer.cpp:1298` | 仅 `Game` 活跃阅读态驱动 VM；复活标题独立 Settings/Load 覆盖层 | Stage 0 |
| **B-05** | **P1** | 宽屏/3D 机型判定不精准（未区分 New 2DS XL 无 3D 但支持宽屏） | `renderer.cpp:96-108,221-229` | 基于 `CFGU_GetSystemModel` 精确建表：仅 Old 2DS 禁宽屏；Old 2DS & New 2DS XL 禁 3D | Stage 0 |
| **B-06** | **P1** | `tools/banner_assets.py` 重复生成旧版 RSF 导致配置漂移 | `tools/banner_assets.py:39-42,234-237` | 移除重复模板生成，锁定 `assets_native/zato.rsf` 为唯一真源 | Stage 0 |
| **B-07** | **P1** | `pack_cia_win.py` 缺少 SMDH/N3DS 与 RomFS 音频清单校验 | `scripts/pack_cia_win.py:85-111` | 扩展 Gate 1 字节级校验（SMDH、ExHeader、Banner ≤ 256KiB、RomFS 81 音频全存在） | Stage 0 |
| **B-08** | **P1** | `pack_cia_win.py` 依赖脆弱的 `mklink /J` 目录联接 | `scripts/pack_cia_win.py:57-62` | 改为跨文件系统稳健 staging/直传并校验 RomFS 展开文件数 | Stage 0 |
| **B-09** | **P1** | 老 3DS 无条件调用 `osSetSpeedupEnable(true)` | `source_engine/src/main.cpp:135` | 仅在 `HardwareProfile::is_new_3ds == true` 时调用 | Stage 1 |
| **B-10** | **P1** | 存档 `subtitle_dock` / `lang_mode` 未校验可致永久无字幕 | `script_vm.cpp:1226`; `renderer.cpp:687-690,1401-1406` | 升级 Save v3，强校验全部枚举范围与 PC 边界，越界自动回落安全默认值 | Stage 1 |
| **B-11** | **P1** | `playMusic` 失败后仍写入 `current_bgm_name` 掩盖静音 | `script_vm.cpp:886` | 仅在 `audio.playMusic()` 返回 `true` 时写入当前曲目名 | Stage 0 |
| **B-12** | **P1** | 存档存在性仅靠文件大小判定，坏档被识别为有效槽 | `script_vm.cpp:1108,1194-1197` | Save v3 强制魔数 + 版本 + CRC32 校验，坏档显式标损拒载 | Stage 1 |
| **B-13** | **P1** | `screen_mode` 设置重启后从未生效 | `script_vm.cpp:302` | 启动加载配置后立即调用 `renderer.applyConfig(cfg)` | Stage 1 |
| **B-14** | **P1** | 老 3DS/2DS 无 ZL/ZR 且下屏阅读模式缺快存/快读按钮 | `main.cpp:552,559`; `renderer.cpp:1059-1064,1405-1406` | 下屏副屏底栏与纯净阅读模式底栏均常驻快存/快读触控入口 | Stage 2 |
| **B-15** | **P1** | 音频/视频线性堆分配失败无分级降级（老 3DS 易全静音） | `audio_engine.cpp:300-321`; `video_player.cpp:179-202` | SFX 槽位按 4→2→1 阶梯降级；视频缓冲在 `IntroMovie` 退出后立即释放 | Stage 1 |
| **B-16** | **P1** | 字库常驻 9 页 9.0 MiB + 纹理缓存 40 槽无字节上限，威胁老 3DS 64MB | `font_baker.py:53-63`; `renderer.cpp:331` | 字库裁至 ≤4 页（≤4 MiB）；纹理缓存增加字节+槽位双上限分档 | Stage 1 |
| **B-17** | **P1** | 标题下屏 logo（底边 y=130）与菜单前两行（起点 y=96）重叠 34px + 强制 `EN_ONLY` | `renderer.cpp:884,1286-1312` | 重建标题零重叠栅格并全面接入双语 UI 字符串 | Stage 2 |
| **B-18** | **P2** | `script_vm.cpp:499` 硬编码 `"PROLOGUE"` 与编译首章 `"start"` 不一致 | `script_vm.cpp:499`; `_compile_report.json:19` | 从 `.zbin` 章节表动态取首章显示名，消除硬编码 | Stage 1 |
| **B-19** | **P2** | Backlog 滚动无上限，滚过头后列表空白 | `main.cpp:572,580`; `renderer.cpp:1078` | 按总记录数与可视行数严格 clamp `backlog_scroll`，并配原作滚动条 | Stage 2 |
| **B-20** | **P2** | `string_table.cpp` 读取截断时仍返回 `true`，静默丢台词 | `string_table.cpp:21-30` | 文件提前 EOF 或条数不匹配时立即返回 `false` 并记入启动诊断日志 | Stage 1 |
| **B-21** | **P2** | `font.cpp:144` 未校验 `g.size_idx < n_sizes`，坏 `font.bin` 可越界写 | `font.cpp:144` | 读取每个 glyph 时强制断言 `size_idx < n_sizes && page < pages` | Stage 1 |
| **B-22** | **P2** | `video_player.cpp:196` 在确认片头音频可读前先 `stopMusic(0)` | `video_player.cpp:196` | 移至视频与 WAV 校验通过后再停背景音乐 | Stage 1 |
| **B-23** | **P2** | `pack_cia_win.py:76-79` 裸搜首个 `b"NCCH"` 定位可能误命中；Gallery 缩略图 100×56 绘成 100×48 压扁 14.3% | `pack_cia_win.py:76-79`; `renderer.cpp:1202` | 按 CIA 头精确节偏移定位 NCCH；Gallery 缩略图统一等比 `96×54` | Stage 0 / 2 |

---

## 七、分期重构路线图（Stage 0 – Stage 5，工头模式执行编排）

> 每完成 1 个 Stage 均须跑通对应编译/门禁测试并更新工头 `HANDOFF.md`；以下每个 Stage 均已拆分为聚焦 1–2 核心文件的高智苦工工单，确保监工高效验收、零返工。

### Stage 0：致命止血、全系解锁与零静音底座（预计 3–4 张工单）
- **目标**：彻底清零图一（老 3DS 拒启）与图二（无声、Start 空框卡死、Settings 串台）全部 4 个 P0，建立构建期 Gate 1 字节门禁。
- **核心任务**：
  1. **S0-T01（RSF/SMDH/构建门禁）**：删除 `docker_build_3ds.sh:101` 的 `new3ds` 标志；`assets_native/zato.rsf` 补齐 `csnd:SND` 权限与依赖；清理 `banner_assets.py` 重复 RSF；重写 `pack_cia_win.py` 去除 `mklink /J` 并升级 Gate 1 字节校验（SMDH/ExHeader/NCCH 精确偏移/RomFS 81 音频实证）。
  2. **S0-T02（双后端零静音音频）**：重构 `audio_engine.h/cpp` 引入 `NdspBackend` + `CsndBackend` 自动回退与线性堆阶梯降级；修复 `script_vm.cpp:886` 播放失败谎报。
  3. **S0-T03（严格状态机 + 开场礼仪 + 机型画像）**：建立 `HardwareProfile`；`main.cpp` 严格按 `AppMode` 门控 `vm.update(dt)` 并启用标题独立 `Settings`/`Load` 覆盖层；`renderer.cpp` 空文本隐藏黑框；`script_vm.cpp` 长 `hard` 停顿支持按 A/触屏提示并跳过；修正宽屏/3D 6 机种判定表。
- **准出门禁**：Docker 编译 0 警告 + `pack_cia_win.py` Gate 1 全绿 + Azahar 在“无 `dspfirm.cdc` 老 3DS 模式”正常发声、Start 不空框可推进、Settings 退回 Title。

### Stage 1：老 3DS 64MB/268MHz 稳态底座与 23 项 Bug 扫尾（预计 3–4 张工单）
- **目标**：把常驻内存打进 Old 3DS 22 MiB 安全线、老机片头流畅同步、Save v3 落地、PC 无头 VM 干跑全部 17,514 条指令 0 异常。
- **核心任务**：
  1. **S1-T01（字库瘦身 ≤ 4 MiB + 越界防护）**：重构 `font_baker.py` 收敛为 3 档字号（12/14/16px + 对应宽屏档），验证页数 ≤ 4 页；`font.cpp` 补 `size_idx`/`page` 越界校验。
  2. **S1-T02（老机 1/2 IDCT 片头 + 内存双上限缓存）**：`video_player.cpp` 在 `Compact` 档启用 `libjpeg` `1/2 IDCT` + 音频时钟主控丢帧 + 退出释放缓冲 + 延后 `stopMusic`；`renderer.cpp` 为纹理缓存增加按字节与槽位双上限分档 + `HardwareProfile` 粒子上限分级 + 仅 New 3DS 调 `osSetSpeedupEnable(true)`。
  3. **S1-T03（Save v3 + 边界Bug清零 + PC 无头 VM 压测器）**：升级 Save v3（CRC32 + 全枚举范围校验 + v2 迁移）；启动同步应用 `screen_mode`；修复 `string_table.cpp` 截断返回值与首章名硬编码；编写 `tools/vm_headless_test` 干跑全部 17,514 条指令与坏档用例。
- **准出门禁**：Gate 2 PC 无头压测 17,514 指令全通过 + 老 3DS 模式片头帧率 ≥ 18fps 音画同步 + 实测常驻内存 ≤ 22 MiB。

### Stage 2：彻底去“AI 味”——原作苏联档案美学双屏重构与 100% 演出闭环（预计 4–5 张工单）
- **目标**：彻底消灭 3×3 暗黑卡片、常驻 FPS/路径调试栏、按钮 6.15→2.18 压扁与标题 34px 重叠；实现 100% 汉化与精致演出。
- **核心任务**：
  1. **S2-T01（原作 GUI 烘焙管线与九宫格引擎）**：扩展 `tex_baker.py` 接入原作 `textboxcg` / `frame` / `notify` / `skip` / `slot_*` / `choice_*` / `check_*` / `radio_*` / `slider/*` / `scrollbar/*`，并内置两项离线预处理（`ep1`–`ep3`/`zatotitle` 亮度抠底、`slot_idle/hover` 边缘连通去白保留 `NO SIGNAL` 白字）；在 `renderer.cpp` 实现 `drawNineSlice()` 与严格等比校验。
  2. **S2-T02（Splash / 首次语言初选 / 标题零重叠双语）**：重绘 Splash 氛围下屏；实装首次启动苏联档案风语言初选屏；重写标题下屏布局消除 34px 重叠与 `EN_ONLY` 硬编码（暖琥珀金 `#E8D47A` 与暗红 `#9E2A2B` 协作）。
  3. **S2-T03（方案 A 档案副屏 + 可选去 AI 化快捷面板 + 纯净阅文 + 全套子菜单）**：实装方案 A 苏联 CRT 档案副屏为默认、去 AI 化提亮小字版 3×3 快捷面板为设置可选项、以及下屏纯净阅读器；重写 Settings（补齐下屏风格、字号设置、3D 景深与音频后端提示）、Backlog（接入滚动条并修复滚空上限）、Gallery（统一 `96×54` 等比）及隐藏工程诊断页。
  4. **S2-T04（100% 译文闭环 + 全演出复核）**：补齐 `translations/zh_cn.json` 剩余 24 句至 11,975/11,975（100.00%）；复核并补齐 `OP_WITH_TRANS`、黑白场过渡、BGM 真实平滑淡入淡出、NVL 与 `DATE_SHOW` 演出细节。
- **准出门禁**：Azahar 逐屏视觉验收，对照第 4.1 节 8 条 AI 味反模式黑名单逐项签字清零。

### Stage 3：真 800×240 宽屏美术与 4 层可调裸眼 3D + 3D Banner 精修（预计 2–3 张工单）
- **目标**：告别“只有字高清的伪宽屏”，把 800×240 物理子像素与裸眼 3D 打造为肉眼震撼的核心招牌。
- **核心任务**：
  1. **S3-T01（真 800×240 宽屏贴图升级）**：升级 `tex_baker.py` 将 16:9 背景/CG 烘焙为 800×240 物理像素 ETC1；`renderer.cpp` 适配 1:1 宽屏直出与 400×240 硬件抗锯齿下采样，确认总 CIA 体积稳定在 ~138–143 MB。
  2. **S3-T02（4 层可调 3D 视差 + 标题/画廊立体 + Banner 精修）**：升级 4 层景深管线与 Settings 3 档景深调节；将标题 `main_menu` 拆层实现真实立体视差；画廊启用立体预览；精修 `build_3d_banner.py` 立体眼距并校验 `<= 262,144 B`。
- **准出门禁**：800×240 与 400×240 3D 切换平滑无重影无黑边；Banner 字节与实机立体观感达标。

### Stage 4：自动化量化账本与四重门禁全量验收（预计 2 张工单）
- **目标**：建立永不失真的机器指标账本，跑通 Gate 1–4 全部验收项并产出实测日志。
- **核心任务**：
  1. **S4-T01（`emit_metrics.py` 与性能埋点）**：在引擎 `audit_log.txt` 增补帧时间 P50/P95/P99、纹理预读命中率、音频后端与欠载数、线性堆/RAM 峰值水位；编写 `tools/emit_metrics.py` 生成 `dist/build_metrics.json` 并自动回写文档与 README 指标表。
  2. **S4-T02（双模回归 + 真机封板 + 社区老机灰度包）**：完成 Azahar 新/老双模（含无 `dspfirm.cdc`）全流程自动化截图留档；通过 `ftp_deploy.py` 推送至 New 3DS（`10.125.19.40:5000`）拉回实测 `audit_log.txt` 并清除历史残留 `crash_dump_00000003.dmp`；整理老 3DS / 老 2DS 社区内测检查表。

### Stage 5：去 AI 味品牌重构与对外实证发布包（预计 1–2 张工单）
- **目标**：彻底撕掉“AI 许愿移植”标签，以高审美胶片质感和无可辩驳的硬核量化证据重新发布。
- **核心任务**：
  1. 废除旧版 Tailwind 卡片风 `promo.png`，基于原作黑白噪点胶片美学与真机实拍重新设计发布主图。
  2. 生成完整对外技术实证包：双语 `README.md` / `README.zh-CN.md` 同步 `build_metrics.json` 数据、800×240 vs 400p 微距锐度对比图、3D CGFX 旋转 Banner 动图、4 层 3D 景深示意图、老/新 3DS 多机种实测表与《致 3DS 吧友：v2.0 引擎重写与实测透明报告》。

---

## 八、硬核成果对外量化实证模板（由 `build_metrics.json` 自动驱动）

> 下表结构将直接作为 `tools/emit_metrics.py` 的输出契约，v2.0 封板时所有 `待实测回填` 字段由 CI 与实机日志自动写入，**绝不手工编造**：

| 硬核指标维度 | v1.3 实测基线 | v2.0 目标与验证来源 | 玩家直接感知价值 |
| :--- | :--- | :--- | :--- |
| **原创自研引擎规模** | 6,136 行 C++17 + 5,554 行工具链（0 Ren'Py） | 自动统计 (`emit_metrics.py`) | 真正原生掌机引擎，秒启低耗而非脚本虚拟机套壳 |
| **剧本编译密度与汉化** | 17,514 指令 (12.24B/op) / 99.80% 汉化 | 17,514 指令 / **100.00% (11,975/11,975)** | 开机首屏即选双语，`L` 键 0ms 切 EN / 上英下中 / ZH |
| **全系列机种兼容** | 仅 New 3DS（老 3DS HOME 拒启） | **全系 6 机种单包通吃**（Gate 1 + Gate 3/4） | 老 3DS / 老 2DS 流畅玩，新 3DS 自动解锁 804MHz/L2 |
| **开箱即响音频兼容** | 缺 `dspfirm.cdc` 静默无声 | **NDSP + CSND 双后端零静音**（Gate 3 强测） | 无需折腾任何固件导出，装完直接出声 |
| **真宽屏与字库内存** | 400px 放大伪宽屏 / 字库 9.0 MiB | **真 800×240 ETC1 底图 / 字库 ≤ 4.0 MiB** | 画面与文字双真高清，老 3DS 内存余量翻倍 |
| **裸眼 3D 与首页包装** | 正片 3 层固定 / 标题平面 / 8s 3D Banner | **全场景 4 层可调 3D（含标题/画廊）+ 精修 3D Banner** | 从 HOME 菜单到标题再到正片，全程第一方立体仪式感 |
| **原作美学资产还原** | 仅用 10/81 (12.3%)，按钮变形至 35.5% | **全族九宫格/等比接入，变形误差 ≤ 5%，0 调试条** | 彻底消除 AI 调试后台感，忠实还原苏联胶片文艺气质 |
| **实机性能与稳定性** | 新机正片 59.8fps / 片头 41.8fps / 残留崩溃转储 | **新/老机 P50/P95/P99 + 预读命中率 + 0 崩溃 0 欠载** | 公开实测日志与双模回归截图，拒绝口头承诺 |

---

> **封板状态**：v2.0 架构决策总纲与 UI 细项（经 `dist/zato_v2_ui_preview.html` 1:1 真实素材预览验证）已全部拍板封板。下一步可直接新开或继续工头窗口，按本总纲从 **Stage 0（S0-T01 至 S0-T03）** 正式启动代码重构落地。
