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

# Core Steam-original GUI textures baked as persistent UI sheets (S2-T02a).
# (relative source path, baked name, exact target width, exact target height,
#  crop transparent border before scaling)
GUI_TEXTURES = [
    # textbox.png is 1280x233 with fully transparent margins (real ink area
    # ~ (150, 30, 1130, 233)); crop to the bbox first so the scaled texture
    # fills the sheet instead of shrinking inside huge transparent padding.
    ("gui/textbox.png",                   "gui_textbox",   392,  84, True),
    ("gui/namebox.png",                  "gui_namebox",   136,  24, False),
    ("gui/main_menu.png",                 "gui_main_menu", 400, 240, False),
    ("gui/game_menu.png",                "gui_game_menu", 320, 240, False),
    ("gui/nvl.png",                       "gui_nvl",       400, 240, False),
    ("gui/frame.png",                     "gui_frame",     300, 125, False),
    ("gui/button/idle_background.png",    "gui_btn_idle",  160,  26, False),
    ("gui/button/hover_background.png",  "gui_btn_hover", 160,  26, False),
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


def bake_single(src: Path, dst_png: Path, dst_t3s: Path, max_w: int, max_h: int, quality: str = "high") -> dict:
    with Image.open(src) as im:
        orig_w, orig_h = im.size
        alpha = has_meaningful_alpha(im)
        im = im.convert("RGBA" if alpha else "RGB")

        # Scale preserving aspect ratio to fit 3DS top screen (400x240)
        scale = min(max_w / orig_w, max_h / orig_h, 1.0)
        new_w = max(1, int(round(orig_w * scale)))
        new_h = max(1, int(round(orig_h * scale)))
        if (new_w, new_h) != (orig_w, orig_h):
            im = im.resize((new_w, new_h), Image.Resampling.LANCZOS)

        dst_png.parent.mkdir(parents=True, exist_ok=True)
        im.save(dst_png, format="PNG", optimize=True)

        fmt = "etc1a4" if alpha else "etc1"
        t3s_content = f"--atlas -f {fmt} -z auto -q {quality}\n{dst_png.name}\n"
        dst_t3s.write_text(t3s_content, encoding="utf-8")

        return {
            "orig_size": [orig_w, orig_h],
            "baked_size": [new_w, new_h],
            "has_alpha": alpha,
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


def bake_gui(src_root: Path, stage_dir: Path) -> list:
    """Bake the 8 core Steam-original GUI textures for the persistent UI slots.

    Exact target sizes per spec; Lanczos downscale + light unsharp sharpening;
    RGBA8888 format so alpha edges stay crisp (no ETC ringing artifacts).
    """
    stage_dir.mkdir(parents=True, exist_ok=True)
    done = []
    for rel, name, tw, th, crop_border in GUI_TEXTURES:
        src = src_root / rel
        if not src.is_file():
            print(f"[WARN] GUI source missing, skipped: {src}")
            continue
        with Image.open(src) as im:
            alpha = has_meaningful_alpha(im)
            im = im.convert("RGBA")
            if crop_border:
                # Drop the fully transparent border (e.g. textbox.png's
                # 150px left/right + 30px top padding) so the visible art
                # fills the target size after scaling.
                bbox = im.getbbox()
                if bbox is not None:
                    im = im.crop(bbox)
            if im.size != (tw, th):
                im = im.resize((tw, th), Image.Resampling.LANCZOS)
                # Light sharpening to recover crispness lost to the downscale.
                im = im.filter(ImageFilter.UnsharpMask(radius=1.2, percent=55, threshold=2))
            dst_png = stage_dir / f"{name}.png"
            dst_t3s = stage_dir / f"{name}.t3s"
            im.save(dst_png, format="PNG", optimize=True)
            # rgba8888: no block compression, transparent edges stay artifact-free.
            dst_t3s.write_text(f"--atlas -f rgba8888 -z auto -q high\n{dst_png.name}\n", encoding="utf-8")
        done.append({"name": name, "rel_path": rel, "size": [tw, th], "has_alpha": alpha,
                     "format": "rgba8888", "t3x_name": f"{name}.t3x"})
    return done


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    p = argparse.ArgumentParser(description="Bake Steam Z.A.T.O. images for 3DS tex3ds (ETC1/ETC1A4).")
    p.add_argument("--raw-dir", type=Path, default=root / "raw_steam_assets")
    p.add_argument("--out-dir", type=Path, default=root / "baked_romfs")
    p.add_argument("--max-w", type=int, default=400)
    p.add_argument("--max-h", type=int, default=240)
    p.add_argument("--thumb-w", type=int, default=100)
    p.add_argument("--thumb-h", type=int, default=56)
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

        meta = bake_single(src, dst_png, dst_t3s, args.max_w, args.max_h)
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
