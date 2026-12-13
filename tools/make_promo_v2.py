#!/usr/bin/env python3
"""Generate Soviet film archive promo banner from real build_metrics.json & Steam art."""
import json
import os
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
METRICS = json.loads((ROOT / "docs" / "build_metrics.json").read_text(encoding="utf-8"))


def load_font(size: int, cjk: bool = False):
    candidates = (
        [
            str(Path(os.getenv("WINDIR", "")) / "Fonts" / "SourceHanSansCN-Medium.otf"),
            str(Path(os.getenv("WINDIR", "")) / "Fonts" / "NotoSansSC-VF.ttf"),
            str(Path(os.getenv("WINDIR", "")) / "Fonts" / "msyh.ttc"),
        ]
        if cjk
        else [str(ROOT / "raw_steam_assets" / "cour.ttf"), str(Path(os.getenv("WINDIR", "")) / "Fonts" / "consola.ttf")]
    )
    for p in candidates:
        if Path(p).exists():
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def main() -> None:
    W, H = 1280, 720
    canvas = Image.new("RGB", (W, H), (8, 8, 10))

    # Background: darkened original main_menu.png film composition
    mm_path = ROOT / "raw_steam_assets" / "gui" / "main_menu.png"
    if mm_path.exists():
        mm = Image.open(mm_path).convert("RGB").resize((W, H), Image.Resampling.LANCZOS)
        mm = mm.point(lambda v: int(v * 0.42))
        canvas.paste(mm, (0, 0))

    draw = ImageDraw.Draw(canvas, "RGBA")
    # Left analog darkroom panel overlay
    draw.rectangle([0, 0, 560, H], fill=(10, 10, 13, 218))
    draw.line([(560, 0), (560, H)], fill=(232, 212, 122, 170), width=2)

    # Outer film frame hairlines
    draw.rectangle([28, 28, W - 28, H - 28], outline=(58, 57, 54, 220), width=1)
    draw.rectangle([28, 28, 42, 32], fill=(158, 42, 43, 240))  # restrained Soviet red index mark

    f_title = load_font(56, False)
    f_sub = load_font(22, True)
    f_hdr = load_font(18, False)
    f_body = load_font(17, True)
    f_small = load_font(15, False)

    # Title emblem
    draw.text((54, 58), "Z.A.T.O. // 3DS", font=f_title, fill=(216, 214, 207, 255))
    draw.text((56, 124), "我爱这世界及其万物  //  v2.0 NATIVE ENGINE", font=f_sub, fill=(232, 212, 122, 255))
    draw.line([(54, 166), (520, 166)], fill=(58, 57, 54, 255), width=1)

    m_code = METRICS["codebase"]
    m_scr = METRICS["script"]
    m_ast = METRICS["assets"]
    m_art = METRICS["artifacts"]

    specs = [
        ("NATIVE C++17 ENGINE", f"{m_code['cpp_lines']:,} LOC C++17 + {m_code['python_lines']:,} LOC Python (0 Ren'Py)"),
        ("ALL 6 CONSOLES", "Old 3DS / XL / 2DS (Compact 64M) + New 3DS / XL / 2DS XL (804MHz)"),
        ("ZERO-MUTE AUDIO", "NDSP Primary + CSND Auto-Fallback (84 WAV, 0 external files)"),
        ("TRUE 800x240 WIDE", f"{m_ast['wide_800x240_tex_count']} Full-Screen 800x240 ETC1 + 4-Layer Adjustable 3D"),
        ("FONT & MEMORY", f"{m_ast['font_pages']} Atlas Pages (<=4.0 MiB RAM, {m_ast['font_glyphs']:,} glyphs)"),
        ("100% BILINGUAL", f"{m_scr['translated_zh_lines']:,} / {m_scr['dialogue_lines']:,} lines ({m_scr['translation_coverage_pct']}%) | Save v3 CRC32"),
        ("VERIFIED CIA", f"{m_art['cia_mib']} MiB | Banner {m_art['banner_bytes']:,} B | Gate 1 & 2 Passed"),
    ]

    yy = 192
    for k, v in specs:
        draw.rectangle([54, yy + 4, 58, yy + 22], fill=(232, 212, 122, 220))
        draw.text((70, yy), k, font=f_hdr, fill=(232, 212, 122, 255))
        draw.text((70, yy + 24), v, font=f_body, fill=(216, 214, 207, 235))
        yy += 66

    draw.text((54, H - 62), f"VORKUTA-5 ARCHIVE  |  SHA: {METRICS['git_sha']}  |  MIT CODE LICENSE",
              font=f_small, fill=(181, 177, 166, 210))

    # Right side: crisp dual-screen mockup preview using real Steam assets
    top_x, top_y, top_w, top_h = 620, 96, 580, 348
    if mm_path.exists():
        top_art = Image.open(mm_path).convert("RGB").resize((top_w, top_h), Image.Resampling.LANCZOS)
        canvas.paste(top_art, (top_x, top_y))
    draw.rectangle([top_x, top_y, top_x + top_w, top_y + top_h], outline=(232, 212, 122, 210), width=2)
    draw.text((top_x, top_y - 26), "TOP SCREEN  800x240 TRUE WIDE  /  4-LAYER 3D", font=f_small, fill=(181, 177, 166, 230))

    # Simulated textbox on top screen
    tb_path = ROOT / "raw_steam_assets" / "gui" / "textbox.png"
    if tb_path.exists():
        tb = Image.open(tb_path).convert("RGBA")
        bbox = tb.getbbox()
        if bbox:
            tb = tb.crop(bbox)
        tb = tb.resize((top_w - 20, 118), Image.Resampling.LANCZOS)
        canvas.paste(tb, (top_x + 10, top_y + top_h - 126), tb)
    draw.text((top_x + 30, top_y + top_h - 104), "Did you know that our Sun is a very unusual star?",
              font=load_font(17, False), fill=(216, 214, 207, 255))
    draw.text((top_x + 30, top_y + top_h - 74), "你可知道，我们的太阳是一颗极为奇特的恒星？",
              font=load_font(17, True), fill=(200, 214, 223, 255))

    # Bottom screen CRT archive subscreen preview
    bot_x, bot_y, bot_w, bot_h = 740, 466, 340, 210
    draw.rectangle([bot_x, bot_y, bot_x + bot_w, bot_y + bot_h], fill=(12, 12, 15, 240), outline=(58, 57, 54, 255), width=1)
    draw.rectangle([bot_x + 12, bot_y + 12, bot_x + bot_w - 12, bot_y + bot_h - 42], outline=(232, 212, 122, 160), width=1)
    draw.text((bot_x + 28, bot_y + 52), "VORKUTA-5 // ARCHIVE", font=f_hdr, fill=(232, 212, 122, 255))
    draw.text((bot_x + 28, bot_y + 84), "LANG: EN + ZH   |   [L] SWITCH", font=f_small, fill=(181, 177, 166, 230))
    draw.text((bot_x + 28, bot_y + 180), "[L] LANG   [SEL] READER   [X] LOG   [STA] MENU", font=load_font(12, False), fill=(232, 212, 122, 220))

    (ROOT / "release").mkdir(parents=True, exist_ok=True)
    (ROOT / "docs" / "assets").mkdir(parents=True, exist_ok=True)
    canvas.save(ROOT / "release" / "zato-3ds-promo.png", optimize=True)
    canvas.save(ROOT / "docs" / "assets" / "promo.png", optimize=True)
    print("[PROMO] Wrote release/zato-3ds-promo.png & docs/assets/promo.png")


if __name__ == "__main__":
    main()
