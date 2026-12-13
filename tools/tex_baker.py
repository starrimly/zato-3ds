#!/usr/bin/env python3
"""Texture baker for Z.A.T.O. 3DS Native Port.

Processes all 506 Steam images (images/ + gui/) into 3DS-optimized PNGs + .t3s descriptors:
- Backgrounds / CGs (opaque): resized with Lanczos to 400x240 (or 512x256 POT canvas for 3DS GPU),
  and optionally 800x240 wide-mode variants, marked as ETC1 hardware compression (4 bpp).
- Sprites / Overlays / UI (with alpha): resized preserving aspect ratio to fit 400x240,
  marked as ETC1A4 hardware compression (8 bpp).
Generates:
  - baked_romfs/tex_stage/*.png + *.t3s (ready for tex3ds batch compilation to .t3x)
  - baked_romfs/tex_index.json (tag -> numeric texture ID, dimensions, format, has_alpha)
"""
import argparse
import hashlib
import json
from pathlib import Path
from PIL import Image, ImageFilter

IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".webp", ".bmp"}

# Core Steam-original GUI textures baked as persistent UI sheets (Stage 2 + Stage 3).
# (relative source path, baked name, target_w, target_h, mode_flags)
GUI_TEXTURES = [
    ("gui/textbox.png",                    "gui_textbox",      392,  84, "crop"),
    ("gui/textboxcg.png",                  "gui_textboxcg",    392,  84, "crop"),
    ("gui/namebox.png",                    "gui_namebox",      136,  24, ""),
    ("gui/main_menu.png",                  "gui_main_menu",    800, 240, "etc1"),
    ("gui/game_menu.png",                  "gui_game_menu",    320, 240, "darken"),
    ("gui/nvl.png",                        "gui_nvl",          400, 240, ""),
    ("gui/frame.png",                      "gui_frame",        300, 125, ""),
    ("gui/notify.png",                     "gui_notify",       260,  22, "crop"),
    ("gui/skip.png",                       "gui_skip",         120,  22, "crop"),
    ("gui/button/idle_background.png",     "gui_btn_idle",     160,  24, ""),
    ("gui/button/hover_background.png",    "gui_btn_hover",    160,  24, ""),
    ("gui/button/slot_idle_background.png","gui_slot_idle",     94,  60, "dewhite"),
    ("gui/button/slot_hover_background.png","gui_slot_hover",   94,  60, "dewhite"),
    ("gui/button/check_foreground.png",    "gui_check",         12,  22, ""),
    ("gui/button/radio_foreground.png",    "gui_radio",         12,  22, ""),
    ("gui/slider/horizontal_idle_bar.png", "gui_slider_idle",  140,  10, ""),
    ("gui/slider/horizontal_hover_bar.png","gui_slider_hover", 140,  10, ""),
    ("gui/scrollbar/vertical_idle_bar.png","gui_scroll_idle",   10, 120, ""),
    ("gui/scrollbar/vertical_hover_bar.png","gui_scroll_hover", 10, 120, ""),
    ("images/logo/zatotitle.png",          "gui_zatotitle",    220,  44, "luma"),
    ("images/logo/ep1.png",                "gui_ep1",          140,  44, "luma"),
    ("images/logo/ep2.png",                "gui_ep2",          140,  44, "luma"),
    ("images/logo/ep3.png",                "gui_ep3",          140,  44, "luma"),
]


def has_meaningful_alpha(img: Image.Image) -> bool:
    if img.mode not in ("RGBA", "LA", "PA"):
        return False
    alpha = img.getchannel("A")
    lo, hi = alpha.getextrema()
    return lo < 250


def normalize_tag(rel_path: Path) -> str:
    """Convert Ren'Py image relative path to canonical lowercase tag (without extension)."""
    # e.g. images/bg playground.png -> bg playground; images/irina/ijglarec.png -> ijglarec
    stem = rel_path.stem.lower().strip()
    return stem


def bake_single(src: Path, dst_png: Path, dst_t3s: Path, max_w: int, max_h: int, quality: str = "high", crop_bg_margins: bool = False) -> dict:
    with Image.open(src) as im:
        orig_w, orig_h = im.size
        alpha = has_meaningful_alpha(im)

        # Steam painted backgrounds (bgs/) often include wide transparent framing
        # borders around the 16:9/2:1 scene; crop them and composite on black so
        # they bake as opaque wide ETC1 without black sidebars on 3DS.
        if crop_bg_margins and alpha and im.mode in ("RGBA", "LA", "PA"):
            im_rgba = im.convert("RGBA")
            bbox = im_rgba.getbbox()
            if bbox is not None:
                bx0, by0, bx1, by1 = bbox
                cw, ch = bx1 - bx0, by1 - by0
                if (bx0 > 40 or (orig_w - bx1) > 40) and cw > 0 and ch > 0 and (cw / ch) >= 1.4:
                    cropped = im_rgba.crop(bbox)
                    flat = Image.new("RGB", (cw, ch), (0, 0, 0))
                    flat.paste(cropped, (0, 0), cropped.getchannel("A"))
                    im = flat
                    orig_w, orig_h = cw, ch
                    alpha = False

        im = im.convert("RGBA" if alpha else "RGB")

        # True 800x240 physical wide-mode baking for 16:9 opaque backgrounds/CGs (ADR-005).
        wide_tex = False
        if not alpha and orig_w >= 800 and orig_h >= 350 and (orig_w / orig_h) >= 1.5:
            new_w, new_h = 800, 240
            wide_tex = True
        else:
            scale = min(max_w / orig_w, max_h / orig_h, 1.0)
            new_w = max(1, int(round(orig_w * scale)))
            new_h = max(1, int(round(orig_h * scale)))

        if (new_w, new_h) != (orig_w, orig_h):
            im = im.resize((new_w, new_h), Image.Resampling.LANCZOS)
            opacity = im.getchannel("A") if alpha else None
            im = im.convert("RGB").filter(ImageFilter.UnsharpMask(radius=.68, percent=38, threshold=4))
            if opacity is not None:
                im.putalpha(opacity)

        dst_png.parent.mkdir(parents=True, exist_ok=True)
        im.save(dst_png, format="PNG", optimize=True)

        fmt = "etc1a4" if alpha else "etc1"
        t3s_content = f"--atlas -f {fmt} -z auto -q {quality}\n{dst_png.name}\n"
        dst_t3s.write_text(t3s_content, encoding="utf-8")

        return {
            "orig_size": [orig_w, orig_h],
            "baked_size": [new_w, new_h],
            "has_alpha": alpha,
            "wide_tex": wide_tex,
            "format": fmt,
        }


def bake_thumb(src: Path, dst_png: Path, dst_t3s: Path, tw: int, th: int) -> None:
    """Center-crop to 16:9 and downscale for the CG gallery grid."""
    with Image.open(src) as im:
        im = im.convert("RGB")
        w, h = im.size
        target = tw / th
        if w / h > target:
            nw = int(round(h * target))
            left = (w - nw) // 2
            im = im.crop((left, 0, left + nw, h))
        else:
            nh = int(round(w / target))
            top = (h - nh) // 2
            im = im.crop((0, top, w, top + nh))
        im = im.resize((tw, th), Image.Resampling.LANCZOS)
        dst_png.parent.mkdir(parents=True, exist_ok=True)
        im.save(dst_png, format="PNG", optimize=True)
        dst_t3s.write_text(f"--atlas -f etc1 -z auto -q high\n{dst_png.name}\n", encoding="utf-8")


def luminance_to_alpha(im: Image.Image) -> Image.Image:
    """Convert black-background artwork (zatotitle/ep1..ep3) to transparent RGBA via luminance."""
    im = im.convert("RGBA")
    px = im.load()
    w, h = im.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            lum = max(r, g, b)
            if lum < 14:
                px[x, y] = (216, 214, 207, 0)
            else:
                na = min(255, int(lum * 1.15))
                px[x, y] = (r, g, b, min(a, na))
    bbox = im.getbbox()
    if bbox is not None:
        im = im.crop(bbox)
    return im


def flood_remove_white_border(im: Image.Image) -> Image.Image:
    """Flood-fill from image edges to remove outer white matting while keeping internal white text."""
    from collections import deque
    im = im.convert("RGBA")
    px = im.load()
    w, h = im.size
    visited = bytearray(w * h)
    q = deque()

    def is_white(x: int, y: int) -> bool:
        r, g, b, a = px[x, y]
        return a > 0 and r >= 232 and g >= 232 and b >= 232

    for x in range(w):
        if is_white(x, 0):
            q.append((x, 0)); visited[x] = 1
        if is_white(x, h - 1):
            q.append((x, h - 1)); visited[(h - 1) * w + x] = 1
    for y in range(h):
        if is_white(0, y):
            q.append((0, y)); visited[y * w] = 1
        if is_white(w - 1, y):
            q.append((w - 1, y)); visited[y * w + (w - 1)] = 1

    while q:
        cx, cy = q.popleft()
        px[cx, cy] = (0, 0, 0, 0)
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = cx + dx, cy + dy
            if 0 <= nx < w and 0 <= ny < h:
                idx = ny * w + nx
                if not visited[idx] and is_white(nx, ny):
                    visited[idx] = 1
                    q.append((nx, ny))
    bbox = im.getbbox()
    if bbox is not None:
        im = im.crop(bbox)
    return im


def bake_gui(src_root: Path, stage_dir: Path) -> list:
    """Bake Steam-original GUI textures for persistent UI slots (with luma/dewhite/9-slice prep)."""
    stage_dir.mkdir(parents=True, exist_ok=True)
    done = []
    for rel, name, tw, th, mode in GUI_TEXTURES:
        src = src_root / rel
        if not src.is_file():
            print(f"[WARN] GUI source missing, skipped: {src}")
            continue
        with Image.open(src) as im:
            alpha = has_meaningful_alpha(im)
            if mode == "luma":
                im = luminance_to_alpha(im)
                alpha = True
            elif mode == "dewhite":
                im = flood_remove_white_border(im)
                alpha = True
            elif mode == "darken":
                im = im.convert("RGB")
                im = im.point(lambda v: int(v * 0.24))
                alpha = False
            elif mode == "etc1":
                im = im.convert("RGB")
                alpha = False
            else:
                im = im.convert("RGBA")
                if mode == "crop":
                    bbox = im.getbbox()
                    if bbox is not None:
                        im = im.crop(bbox)
            if im.size != (tw, th):
                im = im.resize((tw, th), Image.Resampling.LANCZOS)
                if mode != "darken":
                    im = im.filter(ImageFilter.UnsharpMask(radius=1.1, percent=45, threshold=2))
            dst_png = stage_dir / f"{name}.png"
            dst_t3s = stage_dir / f"{name}.t3s"
            im.save(dst_png, format="PNG", optimize=True)
            fmt = "etc1" if mode in ("etc1", "darken") else "rgba8888"
            dst_t3s.write_text(f"--atlas -f {fmt} -z auto -q high\n{dst_png.name}\n", encoding="utf-8")
        done.append({"name": name, "rel_path": rel, "size": [tw, th], "has_alpha": alpha,
                     "format": fmt, "t3x_name": f"{name}.t3x"})
    return done


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    p = argparse.ArgumentParser(description="Bake Steam Z.A.T.O. images for 3DS tex3ds (ETC1/ETC1A4).")
    p.add_argument("--raw-dir", type=Path, default=root / "raw_steam_assets")
    p.add_argument("--out-dir", type=Path, default=root / "baked_romfs")
    p.add_argument("--max-w", type=int, default=400)
    p.add_argument("--max-h", type=int, default=240)
    p.add_argument("--thumb-w", type=int, default=96)
    p.add_argument("--thumb-h", type=int, default=54)
    p.add_argument("--gui-only", action="store_true",
                   help="only bake the 8 core GUI UI textures (gui_*.t3s)")
    args = p.parse_args()

    stage_dir = args.out_dir / "tex_stage"
    stage_dir.mkdir(parents=True, exist_ok=True)

    if args.gui_only:
        items = bake_gui(args.raw_dir, stage_dir)
        gui_index = {"count": len(items), "items": items}
        (args.out_dir / "gui_index.json").write_text(
            json.dumps(gui_index, indent=2, ensure_ascii=False), encoding="utf-8")
        print(f"[GUI STAGE DONE] {len(items)}/8 GUI textures staged in {stage_dir} "
              f"(RGBA8888, ready for tex3ds)")
        return

    sources = []
    for sub in ("images", "gui"):
        d = args.raw_dir / sub
        if d.is_dir():
            for f in sorted(d.rglob("*")):
                if f.is_file() and f.suffix.lower() in IMAGE_EXTS:
                    sources.append((sub, f))

    index = {"count": 0, "by_tag": {}, "items": []}
    for idx, (sub, src) in enumerate(sources):
        rel = src.relative_to(args.raw_dir).as_posix()
        tag = normalize_tag(src)
        h = hashlib.sha1(rel.encode("utf-8")).hexdigest()[:10]
        base_name = f"tex_{idx:04d}_{h}"
        dst_png = stage_dir / f"{base_name}.png"
        dst_t3s = stage_dir / f"{base_name}.t3s"

        is_bg = rel.startswith("images/bgs/")
        meta = bake_single(src, dst_png, dst_t3s, args.max_w, args.max_h, crop_bg_margins=is_bg)
        entry = {
            "id": idx,
            "tag": tag,
            "rel_path": rel,
            "t3x_name": f"{base_name}.t3x",
            **meta,
        }
        index["items"].append(entry)
        # Prefer images/ over gui/ if tag collides
        if tag not in index["by_tag"] or sub == "images":
            index["by_tag"][tag] = idx

    index["count"] = len(index["items"])
    (args.out_dir / "tex_index.json").write_text(json.dumps(index, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"[TEX STAGE DONE] {index['count']} textures staged in {stage_dir} (ETC1/ETC1A4 ready for tex3ds)")

    # Full bake also refreshes the persistent GUI UI sheets (same 8 textures).
    gui_items = bake_gui(args.raw_dir, stage_dir)
    print(f"[GUI STAGE DONE] {len(gui_items)}/8 GUI textures staged in {stage_dir} (RGBA8888)")

    # ---- CG gallery thumbnails -------------------------------------------
    thumb_dir = args.out_dir / "thumb_stage"
    thumb_dir.mkdir(parents=True, exist_ok=True)
    for old in thumb_dir.glob("thumb_*"):
        old.unlink()
    thumbs = []
    by_tex = {}
    for item in index["items"]:
        rel = item["rel_path"]
        w, h = item["baked_size"]
        if not (rel.startswith("images/cgs/") and w >= 380):
            continue
        name = f"thumb_{len(thumbs):04d}"
        bake_thumb(args.raw_dir / rel, thumb_dir / f"{name}.png", thumb_dir / f"{name}.t3s",
                   args.thumb_w, args.thumb_h)
        by_tex[item["id"]] = len(thumbs)
        thumbs.append({"tex_id": item["id"], "name": f"{name}.t3x", "rel_path": rel,
                       "size": [args.thumb_w, args.thumb_h]})
    (args.out_dir / "thumb_index.json").write_text(
        json.dumps({"thumbs": thumbs, "by_tex": by_tex}, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"[THUMBS] {len(thumbs)} gallery thumbnails staged in {thumb_dir}")


if __name__ == "__main__":
    main()
