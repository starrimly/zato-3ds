#!/usr/bin/env python3
"""Bilingual UI string table for the Z.A.T.O. 3DS native port.

Order matters: the script compiler bakes these into baked_romfs/ui_en.zstr /
ui_zh.zstr and generates source_engine/include/ui_strings.h with matching enum
values, so the C++ engine can index the tables directly.
"""

UI_STRINGS = [
    # --- Title screen ---
    ("title_start", "START", "开始"),
    ("title_continue", "CONTINUE", "继续"),
    ("title_load", "LOAD", "读档"),
    ("title_gallery", "GALLERY", "画廊"),
    ("title_settings", "SETTINGS", "设置"),
    ("title_credits", "CREDITS", "制作人员"),
    ("title_hint", "D-Pad:Select  A:OK  L:Lang", "十字键:选择  A:确认  L:切换语言"),
    ("title_version", "Z.A.T.O. 3DS NATIVE PORT", "Z.A.T.O. 3DS 原生移植版"),

    # --- Bottom dashboard buttons ---
    ("btn_lang", "LANG", "语言"),
    ("btn_dock", "DOCK", "字幕位"),
    ("btn_peek", "PEEK", "对照"),
    ("btn_qsave", "Q.SAVE", "快存"),
    ("btn_qload", "Q.LOAD", "快读"),
    ("btn_auto", "AUTO", "自动"),
    ("btn_log", "LOG", "回顾"),
    ("btn_hide", "HIDE", "隐藏"),
    ("btn_menu", "MENU", "菜单"),
    ("sub_lang", "EN / BI / ZH", "英 / 双 / 中"),
    ("sub_dock", "TOP / BOTTOM", "上屏 / 下屏"),
    ("sub_peek", "R / TAP", "R键/点击"),
    ("sub_qsave", "ZL", "ZL"),
    ("sub_qload", "ZR", "ZR"),
    ("sub_auto", "Y", "Y"),
    ("sub_log", "X", "X"),
    ("sub_hide", "B", "B"),
    ("sub_menu", "START", "START"),
    ("hint_game", "A:Next  R:Peek  <-/->:Back/Skip",
     "A:下一句  R:对照  ←/→:回退/快进"),
    ("hint_reader", "Touch:Next   L:Lang   START:Menu", "触摸：下一句  L：语言  START：菜单"),

    # --- System menu ---
    ("tab_save", "SAVE", "存档"),
    ("tab_load", "LOAD", "读档"),
    ("tab_chapters", "CHAP", "章节"),
    ("tab_gallery", "CG", "画廊"),
    ("tab_settings", "OPT", "设置"),
    ("menu_title", "TITLE", "标题"),
    ("hint_menu", "L/R:Tab   A:Confirm   B:Back",
     "L/R：切页  A：确认  B：返回"),
    ("slot_label", "SLOT", "档位"),
    ("slot_empty", "EMPTY", "空"),
    ("slot_quick", "QUICK SAVE", "快速存档"),
    ("chapter_jump", "JUMP TO CHAPTER", "跳转章节"),
    ("opt_language", "LANGUAGE", "语言"),
    ("opt_dock", "SUBTITLE DOCK", "字幕位置"),
    ("opt_bgm", "BGM VOLUME", "音乐音量"),
    ("opt_sfx", "SFX VOLUME", "音效音量"),
    ("opt_auto", "AUTO DELAY", "自动间隔"),
    ("opt_screen", "TOP SCREEN", "上屏模式"),
    ("opt_return", "RETURN TO TITLE", "返回标题"),
    ("lang_en", "ENGLISH", "英语"),
    ("lang_bi", "EN + ZH", "中英双语"),
    ("lang_zh", "CHINESE", "中文"),
    ("dock_top", "TOP SCREEN", "上屏"),
    ("dock_bottom", "BOTTOM SCREEN", "下屏"),
    ("screen_wide", "WIDE 800x240", "宽屏 800x240"),
    ("screen_3d", "3D 400x240", "立体 400x240"),
    ("sec_short", "s", "秒"),

    # --- Backlog / gallery / credits ---
    ("backlog_title", "BACKLOG", "历史回顾"),
    ("hint_backlog", "D-Pad:Scroll  A:Jump  B:Close", "十字键:滚动  A:跳回  B:关闭"),
    ("gallery_title", "CG ALBUM", "CG 画廊"),
    ("gallery_locked", "[IMAGE LOCKED]", "[图片未解锁]"),
    ("hint_gallery", "D-Pad:Select   A:View   B:Back", "十字键：选择   A：查看   B：返回"),
    ("credits_title", "CREDITS", "制作人员"),
    ("hint_credits", "A:Next   B:Back", "A：下一页   B：返回"),
    ("the_end", "THE END", "完"),
    ("cutscene", "CUTSCENE", "过场动画"),
    ("press_a", "PRESS A", "按 A 继续"),

    # --- Toasts / status ---
    ("toast_saved", "SAVED", "已存档"),
    ("toast_loaded", "LOADED", "已读档"),
    ("toast_no_save", "NO SAVE DATA", "无存档"),
    ("toast_empty", "EMPTY SLOT", "空档位"),
    ("toast_chapter", "CHAPTER JUMP", "章节跳转"),
    ("toast_lang", "LANGUAGE", "语言"),
    ("toast_dock", "SUBTITLE DOCK", "字幕位置"),
    ("toast_auto_on", "AUTO: ON", "自动：开"),
    ("toast_auto_off", "AUTO: OFF", "自动：关"),
    ("toast_skip", "SKIPPED", "已跳过"),
    ("status_story", "STORY", "故事"),
    ("status_fps", "FPS", "帧率"),
    ("status_bgm", "BGM", "音乐"),
    ("status_none", "-", "-"),
    ("status_on", "ON", "开"),
    ("status_off", "OFF", "关"),

    # --- T05: title exit / system menu actions / movie skip ---
    ("title_exit", "EXIT GAME", "退出游戏"),
    ("menu_resume", "RESUME", "返回游戏"),
    ("menu_return_title", "TITLE", "返回标题"),
    ("menu_exit_game", "EXIT", "退出游戏"),
    ("movie_skip_hint", "Press A / START or Tap to Skip", "按 A / START 或点击屏幕跳过"),

    # --- v2.0 Soviet Archive UI & First-Run / Diagnostics ---
    ("title_subtitle", "I Love the World and Everything In It", "我爱这世界及其万物"),
    ("first_lang_title", "SELECT DISPLAY LANGUAGE", "请选择显示语言"),
    ("first_lang_hint", "Press [L] anytime in-game to switch", "游戏中按 [L] 键可随时零延迟切换"),
    ("first_lang_sample", "Did you know that our Sun is a very unusual star?", "你知道吗？太阳是颗很不寻常的星。"),
    ("opt_bottom_style", "BOTTOM PANEL", "下屏风格"),
    ("style_archive", "SOVIET ARCHIVE", "苏联档案副屏"),
    ("style_grid", "QUICK GRID", "快捷面板"),
    ("opt_font_size", "TEXT SIZE", "文字大小"),
    ("font_std", "STANDARD (14px)", "标准 (14px)"),
    ("font_large", "LARGE (16px)", "大字 (16px)"),
    ("opt_depth", "3D DEPTH", "3D 景深强度"),
    ("depth_soft", "SOFT (0.6x)", "柔和 (0.6x)"),
    ("depth_std", "STANDARD (1.0x)", "标准 (1.0x)"),
    ("depth_deep", "DEEP (1.35x)", "深邃 (1.35x)"),
    ("opt_diag", "ENGINE DIAGNOSTICS", "系统与引擎诊断"),
    ("audio_ndsp", "AUDIO: DSP (NDSP)", "音频：DSP 硬件混音"),
    ("audio_csnd", "AUDIO: COMPAT (CSND)", "音频：系统兼容 (CSND)"),
    ("audio_csnd_tip", "Dump DSP via Rosalina for richer mixing", "通过 Rosalina 导出 DSP 固件可获得更佳混音品质"),
    ("audio_none", "AUDIO: UNAVAILABLE", "音频：未就绪"),
    ("slot_corrupted", "CORRUPTED", "存档已损坏"),
    ("intro_skip_hint", "[A] Skip intro wait", "[A] 跳过前奏等待"),
    ("dock_top_btn", "TOP", "上屏"),
    ("dock_bot_btn", "READER", "下屏阅"),
    ("splash_boot", "VORKUTA-5 // ARCHIVE INITIALIZING...", "沃尔库塔-5 // 档案初始化中..."),
    ("opt_text_speed", "TEXT SPEED", "文字速度"),
    ("speed_slow", "SLOW", "慢速"),
    ("speed_std", "STANDARD", "标准"),
    ("speed_fast", "FAST", "快速"),
    ("speed_instant", "INSTANT", "瞬间"),
    ("opt_replay_op", "REPLAY INTRO OP", "重看开场动画"),
    ("toast_rollback", "ROLLED BACK", "已回退"),
    ("toast_deleted", "SAVE DELETED", "存档已删除"),
    ("toast_already_bi", "ALREADY BILINGUAL", "当前已为双语模式"),
    ("confirm_overwrite", "Overwrite Slot %02d?  [A] Yes  [B] No", "覆盖档位 %02d？  [A] 确认  [B] 取消"),
    ("confirm_delete", "Delete Slot %02d?  [A] Yes  [B] No", "删除档位 %02d？  [A] 确认  [B] 取消"),
    ("peek_en_hint", "[R] Hold / Tap: Peek ZH", "[R] 按住/点击：暂译中文"),
    ("peek_zh_hint", "[R] Hold / Tap: Compare EN", "[R] 按住/点击：对照英文"),
    ("peek_bi_hint", "Bilingual Mode  |  <- Back  -> Skip", "中英双语中  |  ← 回退  → 快进"),
    ("hint_save_ops", "A:Save  Y:Delete  B:Back", "A:存档  Y:删除  B:返回"),
    ("hint_load_ops", "A:Load  Y:Delete  B:Back", "A:读档  Y:删除  B:返回"),
    ("accept", "[A] OK", "[A] 确认"),
    ("back", "[B] Back", "[B] 返回"),
]

UI_INDEX = {k: i for i, (k, _en, _zh) in enumerate(UI_STRINGS)}


def generate_header(path) -> None:
    lines = [
        "// AUTO-GENERATED by tools/ui_strings.py via tools/script_compiler.py -- do not edit.",
        "#pragma once",
        "",
        "namespace zato {",
        "enum UiStr : int {",
    ]
    for i, (k, _en, _zh) in enumerate(UI_STRINGS):
        lines.append(f"    UI_{k.upper()} = {i},")
    lines += [
        f"    UI_COUNT = {len(UI_STRINGS)}",
        "};",
        "} // namespace zato",
        "",
    ]
    path.write_text("\n".join(lines), encoding="utf-8")
