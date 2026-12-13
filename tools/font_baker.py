#!/usr/bin/env python3
"""Bitmap font atlas baker for the Z.A.T.O. 3DS native port.

Renders every glyph needed by the game (ASCII / Latin-1 / typographic punctuation /
Cyrillic from the game's Courier font, CJK from Source Han Sans CN) at a fixed set of
pixel sizes into one or more 1024x1024 alpha-only atlases, plus a compact metrics
table the C++ engine uses for layout and drawing.

Outputs (all under baked_romfs/font/):
  atlas_N.png      RGBA PNG (RGB=white, A=coverage)  -> tex3ds -f a8
  atlas_N.t3s      tex3ds descriptor
  font.bin         'ZFNT' metrics table (see below)
  font_preview.png contact sheet for visual QA

font.bin layout (little endian):
  'ZFNT' u32 version=1
  u32 page_count
  u32 size_count
  u32 glyph_count
  sizes[size_count]: u8 px, u8 line_height, u8 baseline, u8 flags
      flags bit0 = "wide" tier: glyphs rasterized at 2x px horizontally
      (kept at full 2x physical resolution) and supersampled vertically
      down to 1x px, so wide-mode rendering is a pure 1:1 pixel blit.
  glyphs[glyph_count] (sorted by size_idx, codepoint), 19 bytes each:
     u32 codepoint
     u8  size_idx
     u8  page
     u16 x, y, w, h        atlas pixel rect of the glyph ink cell
     u16 advance_x64       horizontal advance in 1/64 px
     i8  xoff, yoff        cell top-left relative to (pen_x, line_top)
     u8  pad
"""
import os
import json
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
RAW = ROOT / "raw_steam_assets"
TRANS = ROOT / "translations"
OUT = ROOT / "baked_romfs" / "font"

LATIN_FONT = RAW / "cour.ttf"
FONT_DIR = Path(os.getenv("WINDIR", "")) / "Fonts"
CJK_FONTS = [FONT_DIR / f for f in (
    "SourceHanSansCN-Medium.otf", "NotoSansSC-VF.ttf", "msyh.ttc", "simhei.ttf"
)]
if os.getenv("ZATO_CJK_FONT"):
    CJK_FONTS.insert(0, Path(os.environ["ZATO_CJK_FONT"]))

LATIN_SIZES = CJK_SIZES = [12, 14]
ATLAS_W = 1024
ATLAS_H = 1024
PAD = 3  # glyph padding >= 3px to prevent texture bleed while fitting <= 4 atlas pages

# Wide (800x240 top screen) size tiers: baked as true 2:1 physical pixels.
# Each wide tier at px = 2*base is rasterized at px, keeping horizontal detail
# at full 2x physical resolution while the vertical axis is supersampled and
# downscaled to 1*base px, so font.cpp can blit it 1:1 (no scale_y=0.5 blur).
WIDE_BASE_SIZES = [12, 14]

# Punctuation shared by Latin and CJK typography.  When the CJK face covers
# these code points, always render them with the CJK face so their weight,
# baseline and stroke width match the surrounding Chinese text.
CJK_SHARED_PUNCT = {0x2013, 0x2014, 0x2015, 0x2026, 0x2018, 0x2019, 0x201C, 0x201D, 0x00B7}
PREVIEW_SAMPLE = "没看见，但得了吧！你了解她的，她就是那种——"

def sharpen_alpha(img, is_latin: bool = False):
    """Crisp alpha gamma: strengthen thin Courier Latin strokes while keeping CJK clean."""
    gamma = 0.65 if is_latin else 0.85
    return img.point(lambda a: min(255, int((a / 255.0) ** gamma * 255)))

EXTRA_PUNCT = [
    0x2018, 0x2019, 0x201C, 0x201D, 0x2013, 0x2014, 0x2026, 0x2022, 0x00D7, 0x00B7,
    0x2190, 0x2191, 0x2192, 0x2193, 0x25BC, 0x25B2, 0x25C0, 0x25B6, 0x2605, 0x266A,
    0x2020, 0x2021, 0x203B, 0x00A7, 0x00B0, 0x00B1, 0x00AB, 0x00BB, 0x00A9, 0x00AE,
    0x3000, 0x3001, 0x3002, 0x300A, 0x300B, 0x300C, 0x300D, 0x300E, 0x300F, 0x3010, 0x3011,
    0xFF01, 0xFF08, 0xFF09, 0xFF0C, 0xFF1A, 0xFF1B, 0xFF1F, 0xFF5E, 0xFF0E, 0xFF1C, 0xFF1D,
    0x2014, 0x2026, 0x00B7, 0xFF5B, 0xFF5D, 0xFF08, 0xFF09, 0xFF06, 0xFF07, 0xFF02, 0xFF03,
    0xFF04, 0xFF05, 0xFF0B, 0xFF0F, 0xFF3B, 0xFF3D, 0xFF3F, 0xFF40, 0xFFE5, 0xFFE0, 0xFFE1,
    0x2665, 0x2660, 0x2666, 0x2663, 0x2713, 0x2717, 0x25CF, 0x25CB, 0x25A0, 0x25A1,
]


def load_cmap(path: Path):
    """Return the set of codepoints in a font, or None when it cannot be inspected."""
    try:
        from fontTools.ttLib import TTFont, TTCollection
    except Exception:
        return None
    try:
        if path.suffix.lower() == ".ttc":
            fonts = TTCollection(str(path)).fonts
            return set(fonts[0].getBestCmap().keys())
        return set(TTFont(str(path), lazy=True).getBestCmap().keys())
    except Exception:
        return None


def is_cjk(cp: int) -> bool:
    return (0x2E80 <= cp <= 0x9FFF) or (0xF900 <= cp <= 0xFAFF) or (0xFF00 <= cp <= 0xFFEF) or (0x3000 <= cp <= 0x303F)


def collect_charset() -> set:
    cps = set()
    for cp in range(0x20, 0x7F):
        cps.add(cp)
    for cp in range(0xA0, 0x100):
        cps.add(cp)
    for cp in range(0x400, 0x460):
        cps.add(cp)
    cps.update(EXTRA_PUNCT)

    def add_text(s: str):
        for ch in s:
            if ord(ch) >= 0x20:
                cps.add(ord(ch))

    for _, _, en, zh in json.loads((TRANS.parent / "assets_native/intro_subs.json").read_text(encoding="utf-8"))["cues"]:
        add_text(en + zh)
    zh_path = TRANS / "zh_cn.json"
    if zh_path.exists():
        data = json.loads(zh_path.read_text(encoding="utf-8"))
        for v in data.values():
            if isinstance(v, str):
                add_text(v)
    try:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import ui_strings
        for _k, en, zh in ui_strings.UI_STRINGS:
            add_text(en)
            add_text(zh)
    except Exception as e:  # pragma: no cover
        print("[font] warning: ui_strings not available:", e)
    try:
        import script_compiler
        for _, zh in script_compiler.SPEAKER_MAP.values():
            add_text(zh)
        for v in script_compiler.OVERLAY_ZH.values():
            add_text(v)
    except Exception:
        pass
    # Credits-screen copyright / port notice strings (renderer.cpp drawCreditsBottom).
    for s in [
        "我爱这世界及其万物",
        "原作版权 © FERRY // NOPANAMAMAN",
        "非官方 3DS 移植：starrim",
        "仅供学习交流，无意侵犯版权，版权归原作者所有",
    ]:
        add_text(s)
    # Ensure the visual-QA sample is always baked even if the translation file
    # is temporarily missing/changed.
    add_text(PREVIEW_SAMPLE)
    return cps


class Shelf:
    def __init__(self, w: int, h: int):
        self.w = w
        self.h = h
        self.x = 0
        self.y = 0
        self.row_h = 0

    def alloc(self, w: int, h: int):
        if self.x + w > self.w:
            self.x = 0
            self.y += self.row_h
            self.row_h = 0
        if self.y + h > self.h:
            return None
        pos = (self.x, self.y)
        self.x += w
        self.row_h = max(self.row_h, h)
        return pos


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)

    cjk_font = next((p for p in CJK_FONTS if p.exists()), None)
    if cjk_font is None:
        raise SystemExit("No CJK font found; install Source Han Sans CN / Noto Sans SC.")
    print(f"[font] latin={LATIN_FONT} cjk={cjk_font}")

    latin_cmap = load_cmap(LATIN_FONT)
    cjk_cmap = load_cmap(cjk_font)

    def use_cjk_font(cp: int) -> bool:
        """True for CJK and for shared punctuation the CJK face actually has."""
        return is_cjk(cp) or (
            cp in CJK_SHARED_PUNCT and (cjk_cmap is None or cp in cjk_cmap)
        )

    charset = collect_charset()
    cjk_cps = sorted(cp for cp in charset if is_cjk(cp))
    latin_cps = sorted(cp for cp in charset if not is_cjk(cp))
    print(f"[font] charset: {len(latin_cps)} latin/cyrillic + {len(cjk_cps)} cjk glyphs")

    sizes = sorted(set(LATIN_SIZES) | set(CJK_SIZES))
    # Regular 1:1 tiers first, then the true-2:1 wide tiers (flag bit0=1).
    size_specs = [(px, 0) for px in sizes] + [(2 * b, 1) for b in WIDE_BASE_SIZES]
    size_meta = {}

    # Cache loaded PIL fonts
    pil_fonts = {}

    def get_font(path: Path, px: int):
        key = (str(path), px)
        if key not in pil_fonts:
            pil_fonts[key] = ImageFont.truetype(str(path), px)
        return pil_fonts[key]

    def pick_font(cp: int, px: int):
        """Return (PIL font, stroke_width).

        Every glyph is rendered without a synthetic stroke.  Applying a 1px
        stroke to em dashes/ellipses/quotes (or to Cyrillic at small sizes)
        turns them into thick solid blocks, so stroke is always zero.
        """
        if use_cjk_font(cp):
            return get_font(cjk_font, px), 0
        if latin_cmap is None or cp in latin_cmap:
            return get_font(LATIN_FONT, px), 0
        if cjk_cmap is None or cp in cjk_cmap:
            return get_font(cjk_font, px), 0
        return get_font(LATIN_FONT, px), 0

    records = []
    pages = []  # list of (PIL image, Shelf)
    preview_items = []
    pending_pack = []  # (cp, si, base, ch, adv, xoff, yoff, cw, chh, crop)

    def new_page():
        img = Image.new("L", (ATLAS_W, ATLAS_H), 0)
        pages.append((img, Shelf(ATLAS_W, ATLAS_H)))
        return pages[-1]

    cur_img, cur_shelf = new_page()

    for si, (px, wide) in enumerate(size_specs):
        base = px // 2 if wide else px
        f_latin = get_font(LATIN_FONT, base)
        asc, desc = f_latin.getmetrics()
        line_h = asc + desc
        size_meta[si] = (line_h, asc)
        if wide:
            # All wide tiers (12px/14px) carry the full mixed charset (EN + CJK)
            # so long top-screen lines that fall back to 12px never miss CJK glyphs.
            cps = sorted(set(latin_cps) | set(cjk_cps))
        else:
            cps = latin_cps if px in LATIN_SIZES else []
            if px in CJK_SIZES:
                cps = sorted(set(cps) | set(cjk_cps))
        for cp in cps:
            if wide:
                # True 2:1 physical rasterization: render at px (2x) with no
                # stroke; horizontal detail is kept at 2x physical px and the
                # vertical axis is supersampled down to 1*base px below.
                font = get_font(cjk_font, px) if use_cjk_font(cp) else get_font(LATIN_FONT, px)
                stroke = 0
            else:
                font, stroke = pick_font(cp, px)
            ch = chr(cp)
            try:
                adv = font.getlength(ch)
            except Exception:
                adv = px * 0.5
            tmp_w = int(adv + 2 * PAD + 4 + stroke * 2)
            tmp_h = int(line_h * (2 if wide else 1) + 2 * PAD + 4 + stroke * 2)
            tmp = Image.new("L", (tmp_w, tmp_h), 0)
            d = ImageDraw.Draw(tmp)
            d.text((PAD + 1 + stroke, PAD + 1 + stroke), ch, font=font, fill=255, stroke_width=stroke, stroke_fill=255)
            bbox = tmp.getbbox()
            if bbox is None:
                # whitespace: no ink
                records.append((cp, si, 0, 0, 0, 0, 0, adv, 0, 0))
                continue
            bx0, by0, bx1, by1 = bbox
            cw = bx1 - bx0
            chh = by1 - by0
            xoff = bx0 - (PAD + 1 + stroke)
            yoff = by0 - (PAD + 1 + stroke)
            if wide and chh > 1:
                # Vertical supersample: 2*base px ink -> 1*base px via high
                # quality resampling (Lanczos for tall ink, Box for tiny).
                half_h = max(1, int(round(chh * 0.5)))
                resample = Image.Resampling.LANCZOS if chh >= 8 else Image.Resampling.BOX
                crop = tmp.crop(bbox).resize((cw, half_h), resample)
                chh = half_h
                yoff = int(round(yoff * 0.5))  # vertical metrics in 1*base space
            else:
                crop = tmp.crop(bbox)
            crop = sharpen_alpha(crop, is_latin=not use_cjk_font(cp))
            pending_pack.append((cp, si, base, ch, adv, xoff, yoff, cw, chh, crop))

    # Pack tallest glyphs first across all sizes to minimize shelf waste and fit <= 6 pages.
    pending_pack.sort(key=lambda item: (-item[8], -item[7]))
    for cp, si, base, ch, adv, xoff, yoff, cw, chh, crop in pending_pack:
        pos = cur_shelf.alloc(cw + 1, chh + 1)
        while pos is None:
            cur_img, cur_shelf = new_page()
            pos = cur_shelf.alloc(cw + 1, chh + 1)
        ax, ay = pos
        cur_img.paste(crop, (ax, ay))
        records.append((cp, si, len(pages) - 1, ax, ay, cw, chh, adv, xoff, yoff))
        if base in (12, 14) and cp in (0x41, 0x67, 0x4E2D, 0x6587, 0x2192):
            preview_items.append((ch, base, crop))

    assert len(pages) <= 6, f"Font atlas pages={len(pages)} exceeds 6 MiB budget!"

    # Write atlases as RGBA (white + alpha) so tex3ds -f a8 picks up coverage.
    for i, (img, _shelf) in enumerate(pages):
        rgba = Image.new("RGBA", img.size, (255, 255, 255, 0))
        rgba.putalpha(img)
        png = OUT / f"atlas_{i}.png"
        rgba.save(png, optimize=True)
        (OUT / f"atlas_{i}.t3s").write_text(f"--atlas -f a8 -z auto\natlas_{i}.png\n", encoding="utf-8")

    # Retire only sheets from a previous bake that the new page table no longer references.
    for sheet in OUT.glob("atlas_*.*"):
        number = sheet.stem[6:]
        if sheet.suffix in {".png", ".t3s", ".t3x"} and number.isdigit() and int(number) >= len(pages):
            sheet.unlink()

    # Metrics table
    records.sort(key=lambda r: (r[1], r[0]))
    blob = bytearray(b"ZFNT")
    blob += struct.pack("<IIII", 1, len(pages), len(size_specs), len(records))
    for si, (px, wide) in enumerate(size_specs):
        line_h, asc = size_meta[si]
        blob += struct.pack("<BBBB", px, min(255, line_h), min(255, asc), wide)
    for (cp, si, page, x, y, w, h, adv, xoff, yoff) in records:
        blob += struct.pack("<IBBHHHHHbbB", cp, si, page, x, y, w, h,
                            max(0, min(65535, int(round(adv * 64)))), xoff, yoff, 0)
    (OUT / "font.bin").write_bytes(blob)

    # Preview sheet: existing glyph contact sheet plus two full-sample rows so
    # the em-dash weight can be checked by eye at normal and wide 2:1 tiers.
    def render_sample(px: int, shrink_wide: bool):
        font = get_font(cjk_font, px)
        tmp = Image.new("L", (760, px * 2 + 16), 0)
        ImageDraw.Draw(tmp).text((8, 4), PREVIEW_SAMPLE, font=font, fill=255)
        bbox = tmp.getbbox()
        if bbox is None:
            return Image.new("L", (1, 1), 0)
        crop = tmp.crop(bbox)
        if shrink_wide:
            # Wide tier is baked at 2*base px horizontally and 1*base px
            # vertically.  Shrink the host preview by 0.5x on both axes to
            # restore the 3DS 2:1 pixel aspect and compare it with the 14px row.
            crop = crop.resize(
                (max(1, crop.width // 2), max(1, crop.height // 2)),
                Image.Resampling.LANCZOS,
            )
        return crop

    regular_sample = render_sample(14, False)
    wide_sample = render_sample(28, True)
    label_font = ImageFont.load_default()
    label_w = 112
    pw = max(640, label_w + max(regular_sample.width, wide_sample.width) + 16)
    ph = sum(r[1] + 12 for r in preview_items) + 8
    ph += max(14, regular_sample.height) + 12
    ph += max(14, wide_sample.height) + 12
    sheet = Image.new("L", (pw, ph), 0)
    draw = ImageDraw.Draw(sheet)
    yy = 4
    for ch, px, crop in preview_items:
        sheet.paste(crop, (8, yy))
        yy += px + 12
    draw.text((8, yy + 2), "14px regular:", font=label_font, fill=255)
    sheet.paste(regular_sample, (label_w, yy))
    yy += max(14, regular_sample.height) + 12
    draw.text((8, yy + 2), "wide 2:1 0.5x:", font=label_font, fill=255)
    sheet.paste(wide_sample, (label_w, yy))
    sheet.save(OUT / "font_preview.png")

    total_px = sum(r[5] * r[6] for r in records)
    print(f"[font] {len(records)} glyph records, {len(pages)} atlas page(s), "
          f"{total_px / 1e6:.2f} Mpx ink, font.bin={len(blob)} bytes")


if __name__ == "__main__":
    main()
