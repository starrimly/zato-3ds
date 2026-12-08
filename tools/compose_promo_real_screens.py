#!/usr/bin/env python3
"""Composite 1:1 authentic Z.A.T.O. 3DS top & bottom in-game screens onto the white New 3DS XL Soviet promo."""
import numpy as np
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
BASE_PHOTO = Path(
    r"C:\Users\starrim\.gemini\antigravity\brain\10819fe9-560c-4a63-a61e-252bf7634ddf\zato_3ds_promo_1796749987911.jpg"
)


def load_font(size: int, cjk: bool = False):
    candidates = (
        [
            r"C:\Windows\Fonts\SourceHanSansCN-Medium.otf",
            r"C:\Windows\Fonts\NotoSansSC-VF.ttf",
            r"C:\Windows\Fonts\msyh.ttc",
        ]
        if cjk
        else [str(ROOT / "raw_steam_assets" / "cour.ttf"), r"C:\Windows\Fonts\consola.ttf"]
    )
    for p in candidates:
        if Path(p).exists():
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def luminance_key(img: Image.Image) -> Image.Image:
    """Match renderer/tex_baker luminance keying for black-backed Steam seals."""
    rgba = img.convert("RGBA")
    arr = np.array(rgba, dtype=np.float32)
    lum = 0.299 * arr[:, :, 0] + 0.587 * arr[:, :, 1] + 0.114 * arr[:, :, 2]
    alpha = np.clip((lum - 14.0) / 36.0, 0.0, 1.0) * 255.0
    arr[:, :, 3] = np.minimum(arr[:, :, 3], alpha)
    return Image.fromarray(arr.astype(np.uint8), "RGBA")


def render_top_screen() -> Image.Image:
    """Render 2x supersampled (800x480) authentic 3DS top screen gameplay."""
    S = 2
    W, H = 400 * S, 240 * S
    canvas = Image.new("RGBA", (W, H), (8, 8, 10, 255))

    # Dialogue box geometry matching renderer.cpp drawGameTop/drawTextBox
    box_x, box_w = 6 * S, 388 * S
    box_h = 80 * S
    box_y = H - box_h - 4 * S
    frame_h = box_y - 8 * S
    vx, vy, vw, vh = 6 * S, 4 * S, 388 * S, frame_h

    # Real background inside viewport (crop transparent padding first so it fills edge-to-edge)
    bg_path = ROOT / "raw_steam_assets" / "images" / "bgs" / "classroom.png"
    bg = Image.open(bg_path).convert("RGBA")
    bg_box = bg.getbbox()
    if bg_box:
        bg = bg.crop(bg_box)
    bg = bg.resize((vw + 16 * S, vh), Image.Resampling.LANCZOS)
    canvas.paste(bg, (vx - 8 * S, vy))

    # Real character sprite (Ira) bottom-aligned inside viewport
    spr_candidates = [
        ROOT / "raw_steam_assets" / "images" / "sprites" / "ira" / "uniform" / "iuglare.png",
        ROOT / "raw_steam_assets" / "images" / "sprites" / "ira" / "jacket" / "ijglare.png",
    ]
    spr_path = next((p for p in spr_candidates if p.exists()), None)
    if spr_path:
        spr = Image.open(spr_path).convert("RGBA")
        scale = min(1.0 * S, vh / max(1, spr.height))
        sw, sh = int(spr.width * scale), int(spr.height * scale)
        spr = spr.resize((sw, sh), Image.Resampling.LANCZOS)
        canvas.alpha_composite(spr, (W // 2 - sw // 2, vy + vh - sh))

    # Matte black border bars + crisp 1px Steam white viewport frame
    draw = ImageDraw.Draw(canvas, "RGBA")
    draw.rectangle([0, 0, W, vy], fill=(8, 8, 10, 255))
    draw.rectangle([0, vy + vh, W, H], fill=(8, 8, 10, 255))
    draw.rectangle([0, 0, vx, H], fill=(8, 8, 10, 255))
    draw.rectangle([vx + vw, 0, W, H], fill=(8, 8, 10, 255))
    draw.rectangle([vx, vy, vx + vw, vy + vh], outline=(236, 236, 232, 255), width=S)

    # Steam charcoal-black dialogue box + 1px white border
    draw.rectangle([box_x, box_y, box_x + box_w, box_y + box_h], fill=(10, 10, 12, 242))
    draw.rectangle([box_x, box_y, box_x + box_w, box_y + box_h], outline=(236, 236, 232, 255), width=S)

    # Speaker nameplate (Asya / 阿西娅)
    f_name = load_font(14 * S, True)
    spk = "Ira"
    nw = 66 * S
    nh = 20 * S
    nx = box_x + 12 * S
    ny = box_y - nh + 2 * S
    draw.rectangle([nx, ny, nx + nw, ny + nh], fill=(12, 12, 14, 248))
    draw.rectangle([nx, ny, nx + nw, ny + nh], outline=(236, 236, 232, 255), width=S)
    nb = draw.textbbox((0, 0), spk, font=f_name)
    draw.text((nx + (nw - (nb[2] - nb[0])) // 2, ny + 2 * S), spk, font=f_name, fill=(236, 236, 232, 255))

    # Right-side 64x64 double-lined Asya portrait box
    port_sz = 64 * S
    px = box_x + box_w - port_sz - 8 * S
    py = box_y + (box_h - port_sz) // 2
    draw.rectangle([px, py, px + port_sz, py + port_sz], fill=(10, 10, 12, 255))
    draw.rectangle([px, py, px + port_sz, py + port_sz], outline=(236, 236, 232, 255), width=S)
    draw.rectangle([px + 3 * S, py + 3 * S, px + port_sz - 3 * S, py + port_sz - 3 * S], outline=(236, 236, 232, 255), width=S)
    side_path = ROOT / "raw_steam_assets" / "images" / "sprites" / "asya" / "side as shock.png"
    if side_path.exists():
        pimg = Image.open(side_path).convert("RGBA").resize((port_sz - 8 * S, port_sz - 8 * S), Image.Resampling.LANCZOS)
        canvas.alpha_composite(pimg, (px + 4 * S, py + 4 * S))

    # Real bilingual dialogue lines (ep1_00582)
    f_en = load_font(14 * S, False)
    f_zh = load_font(14 * S, True)
    tx = box_x + 14 * S
    draw.text((tx, box_y + 15 * S), "Read that again and I'll kick your", font=f_en, fill=(240, 238, 232, 255))
    draw.text((tx, box_y + 32 * S), "teeth in.", font=f_en, fill=(240, 238, 232, 255))
    draw.text((tx, box_y + 53 * S), "再念一遍试试，我敲掉你的牙。", font=f_zh, fill=(200, 214, 223, 255))

    # Waiting indicator triangle
    tri_x = box_x + box_w - 84 * S
    tri_y = box_y + box_h - 11 * S
    draw.polygon([(tri_x, tri_y), (tri_x + 7 * S, tri_y), (tri_x + 3.5 * S, tri_y + 5 * S)], fill=(236, 236, 232, 255))
    return canvas


def render_bottom_screen() -> Image.Image:
    """Render 2x supersampled (640x480) authentic 3DS Soviet CRT archive bottom screen."""
    S = 2
    W, H = 320 * S, 240 * S
    canvas = Image.new("RGBA", (W, H), (8, 8, 10, 255))
    draw = ImageDraw.Draw(canvas, "RGBA")

    # Header (y = 0..17)
    draw.rectangle([0, 0, W, 17 * S], fill=(14, 9, 11, 240))
    draw.line([(0, 17 * S), (W, 17 * S)], fill=(58, 57, 54, 255), width=S)
    f12 = load_font(12 * S, True)
    f12_en = load_font(12 * S, False)
    draw.text((8 * S, 2 * S), "ep1", font=f12_en, fill=(216, 214, 207, 255))
    lang_str = "EN / ZH"
    lb = draw.textbbox((0, 0), lang_str, font=f12_en)
    draw.text((W - 8 * S - (lb[2] - lb[0]), 2 * S), lang_str, font=f12_en, fill=(232, 212, 122, 255))

    # Central CRT archive frame
    fx, fy, fw, fh = 14 * S, 34 * S, (320 - 28) * S, 158 * S
    draw.rectangle([fx, fy, fx + fw, fy + fh], fill=(12, 12, 15, 225), outline=(92, 86, 74, 255), width=S)
    draw.rectangle([fx + 3 * S, fy + 3 * S, fx + fw - 3 * S, fy + fh - 3 * S], outline=(58, 57, 54, 180), width=S)

    # Luminance-keyed ep1.png episode seal
    ep1_path = ROOT / "raw_steam_assets" / "images" / "logo" / "ep1.png"
    if ep1_path.exists():
        ep = luminance_key(Image.open(ep1_path))
        bbox = ep.getbbox()
        if bbox:
            ep = ep.crop(bbox)
        scale = min(140.0 * S / ep.width, 44.0 * S / ep.height)
        ew, eh = int(ep.width * scale), int(ep.height * scale)
        ep = ep.resize((ew, eh), Image.Resampling.LANCZOS)
        canvas.alpha_composite(ep, ((W - ew) // 2, fy + 14 * S))

    # Amber / crimson divider line
    draw.line([(fx + 24 * S, fy + 74 * S), (fx + fw - 24 * S, fy + 74 * S)], fill=(58, 57, 54, 255), width=S)
    draw.rectangle([fx + 24 * S, fy + 74 * S, fx + 30 * S, fy + 76 * S], fill=(158, 42, 43, 255))

    # Archive status lines
    def center_text(y, txt, color, font):
        bb = draw.textbbox((0, 0), txt, font=font)
        draw.text(((W - (bb[2] - bb[0])) // 2, y), txt, font=font, fill=color)

    center_text(fy + 84 * S, "语言: 中英双语", (216, 214, 207, 255), f12)
    center_text(fy + 102 * S, "音频: NDSP", (181, 177, 166, 255), f12)
    center_text(fy + 120 * S, "画面: 800x240 WIDE", (232, 212, 122, 255), f12)
    center_text(fy + 138 * S, "点击推进 / 轻触控制", (150, 146, 136, 255), f12)

    # Bottom dock (4 buttons)
    dock = [("[L] 语言", True), ("[SEL] 下屏", False), ("[X] 回顾", False), ("[STA] 菜单", False)]
    bw = 72 * S
    gap = 4 * S
    bx0 = (W - (4 * bw + 3 * gap)) // 2
    by = 204 * S
    bh = 30 * S
    for i, (lbl, act) in enumerate(dock):
        bx = bx0 + i * (bw + gap)
        draw.rectangle([bx, by, bx + bw, by + bh], fill=(17, 17, 20, 235),
                       outline=(232, 212, 122, 255) if act else (58, 57, 54, 255), width=S)
        bb = draw.textbbox((0, 0), lbl, font=f12)
        draw.text((bx + (bw - (bb[2] - bb[0])) // 2, by + (bh - (bb[3] - bb[1])) // 2 - 2 * S),
                  lbl, font=f12, fill=(232, 212, 122, 255) if act else (216, 214, 207, 255))

    return canvas


def find_persp_coeffs(dst_pts, src_pts):
    """Return PIL PERSPECTIVE 8-tuple mapping output (dst_pts) -> input (src_pts)."""
    matrix = []
    for (x, y), (u, v) in zip(dst_pts, src_pts):
        matrix.append([x, y, 1, 0, 0, 0, -u * x, -u * y])
        matrix.append([0, 0, 0, x, y, 1, -v * x, -v * y])
    A = np.array(matrix, dtype=np.float64)
    B = np.array([c for pt in src_pts for c in pt], dtype=np.float64)
    res = np.linalg.solve(A, B)
    return tuple(res.tolist())


def detect_screen_quads(arr: np.ndarray):
    """Robustly fit the inner dark LCD bezel quads on the white New 3DS XL photo."""
    def fit_line(pts):
        pts = np.array(pts, dtype=float)
        # Filter outliers by distance to median slope
        A = np.column_stack([pts[:, 0], pts[:, 1], np.ones(len(pts))])
        _, _, vt = np.linalg.svd(A)
        line = vt[-1]
        # Re-fit inliers only
        dists = np.abs(A @ line) / np.hypot(line[0], line[1])
        inliers = pts[dists < 4.0]
        if len(inliers) >= 4:
            A2 = np.column_stack([inliers[:, 0], inliers[:, 1], np.ones(len(inliers))])
            _, _, vt2 = np.linalg.svd(A2)
            return vt2[-1]
        return line

    def intersect(l1, l2):
        a1, b1, c1 = l1
        a2, b2, c2 = l2
        d = a1 * b2 - a2 * b1
        return ((b1 * c2 - b2 * c1) / d, (c1 * a2 - c2 * a1) / d)

    def scan_bezel(x0, y0, dx, dy, steps=130):
        saw_white = False
        for s in range(steps):
            x, y = int(round(x0 + dx * s)), int(round(y0 + dy * s))
            if not (0 <= x < arr.shape[1] and 0 <= y < arr.shape[0]):
                break
            r, g, b = int(arr[y, x, 0]), int(arr[y, x, 1]), int(arr[y, x, 2])
            if min(r, g, b) > 160:
                saw_white = True
            elif saw_white and (r + g + b) / 3.0 < 90:
                return (x, y)
        return None

    # TOP LCD outer dark bezel
    tt, tb, tl, tr = [], [], [], []
    for x in range(740, 1110, 8):
        p = scan_bezel(x, 60, 0, 1, 140)
        if p and 80 < p[1] < 170:
            tt.append(p)
        p2 = scan_bezel(x, 455, 0, -1, 140)
        if p2 and 360 < p2[1] < 445:
            tb.append(p2)
    for y in range(160, 340, 8):
        p = scan_bezel(620, y, 1, 0, 140)
        if p and 650 < p[0] < 720:
            tl.append(p)
        p2 = scan_bezel(1210, y, -1, 0, 140)
        if p2 and 1110 < p2[0] < 1185:
            tr.append(p2)

    top_quad = [
        intersect(fit_line(tt), fit_line(tl)),
        intersect(fit_line(tt), fit_line(tr)),
        intersect(fit_line(tb), fit_line(tr)),
        intersect(fit_line(tb), fit_line(tl)),
    ]

    # BOT LCD outer dark bezel
    bt, bb, bl, br = [], [], [], []
    for x in range(620, 910, 8):
        p = scan_bezel(x, 375, 0, 1, 140)
        if p and 380 < p[1] < 460:
            bt.append(p)
        p2 = scan_bezel(x, 665, 0, -1, 140)
        if p2 and 545 < p2[1] < 650:
            bb.append(p2)
    for y in range(475, 560, 6):
        p = scan_bezel(470, y, 1, 0, 170)
        if p and 515 < p[0] < 625:
            bl.append(p)
        p2 = scan_bezel(1015, y, -1, 0, 140)
        if p2 and 925 < p2[0] < 995:
            br.append(p2)

    bot_quad = [
        intersect(fit_line(bt), fit_line(bl)),
        intersect(fit_line(bt), fit_line(br)),
        intersect(fit_line(bb), fit_line(br)),
        intersect(fit_line(bb), fit_line(bl)),
    ]
    return top_quad, bot_quad


def inset_quad(quad, px: float):
    """Inset a 4-point quad toward its centroid by `px` pixels to leave a clean 3-4px dark bezel."""
    cx = sum(p[0] for p in quad) / 4.0
    cy = sum(p[1] for p in quad) / 4.0
    out = []
    for x, y in quad:
        vx, vy = cx - x, cy - y
        d = (vx * vx + vy * vy) ** 0.5
        out.append((x + vx / d * px, y + vy / d * px))
    return out


def composite_screen(base: Image.Image, screen: Image.Image, dst_quad) -> Image.Image:
    W, H = base.size
    sw, sh = screen.size
    src_pts = [(0, 0), (sw, 0), (sw, sh), (0, sh)]
    coeffs = find_persp_coeffs(dst_quad, src_pts)
    warped = screen.transform((W, H), Image.Transform.PERSPECTIVE, coeffs, resample=Image.Resampling.BICUBIC)

    # Anti-aliased polygon mask + subtle LCD reflection
    mask = Image.new("L", (W * 2, H * 2), 0)
    md = ImageDraw.Draw(mask)
    md.polygon([(x * 2, y * 2) for x, y in dst_quad], fill=255)
    mask = mask.resize((W, H), Image.Resampling.LANCZOS)

    out = base.convert("RGBA")
    out.paste(warped, (0, 0), mask)
    return out


def main() -> None:
    base = Image.open(BASE_PHOTO).convert("RGB")

    # Exact inner LCD coordinates (TL, TR, BR, BL) calibrated from base console photo
    top_lcd = [(718.0, 99.0), (1144.0, 160.0), (1084.0, 444.0), (658.0, 369.0)]
    bot_lcd = [(658.0, 439.0), (1003.0, 502.0), (881.0, 616.0), (526.0, 540.0)]

    top_img = render_top_screen()
    bot_img = render_bottom_screen()

    composed = composite_screen(base, top_img, top_lcd)
    composed = composite_screen(composed, bot_img, bot_lcd).convert("RGB")

    out_paths = [
        ROOT / "docs" / "assets" / "promo_n3ds_white_soviet.png",
        ROOT / "docs" / "assets" / "promo.png",
        ROOT / "release" / "zato-3ds-promo.png",
    ]
    for p in out_paths:
        p.parent.mkdir(parents=True, exist_ok=True)
        composed.save(p, optimize=True)
        print("[PROMO SAVED]", p)


if __name__ == "__main__":
    main()
