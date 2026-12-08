#!/usr/bin/env python3
"""Generate native 3DS Home Menu assets (48x48 SMDH icon, 256x128 banner, 3s BGM WAV).

The RSF is intentionally not generated here: assets_native/zato.rsf is the
single source of truth for makerom AccessControlInfo / SystemControlInfo.
"""
import subprocess
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    raw = root / "raw_steam_assets"
    out = root / "assets_native"
    out.mkdir(parents=True, exist_ok=True)

    # 1. 48x48 SMDH Icon from Steam gui/icon.ico or fallback
    ico_path = raw / "gui" / "icon.ico"
    icon_out = out / "icon.png"
    if ico_path.exists():
        with Image.open(ico_path) as im:
            im = im.convert("RGBA").resize((48, 48), Image.Resampling.LANCZOS)
            im.save(icon_out)
    else:
        im = Image.new("RGBA", (48, 48), (18, 22, 34, 255))
        draw = ImageDraw.Draw(im)
        draw.rectangle([2, 2, 45, 45], outline=(210, 65, 65, 255), width=2)
        draw.text((6, 17), "ZATO", fill=(240, 240, 245, 255))
        im.save(icon_out)
    print(f"[BANNER] Icon -> {icon_out}")

    # 2. 256x128 Transparent Floating 3D Emblem Banner (no flat rectangular box!)
    # Uses official transparent Z.A.T.O. title logo (images/logo/zatotitle.png) with soft glow & shadow
    # so the 3DS Home Menu renders a floating cutout emblem in 3D space (like Fire Emblem Fates / DQ).
    from PIL import ImageFilter
    logo_path = raw / "images" / "logo" / "zatotitle.png"
    banner_out = out / "banner.png"
    canvas = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
    if logo_path.exists():
        with Image.open(logo_path) as logo:
            logo = logo.convert("RGBA")
            # Crop tightly to non-transparent bounding box
            bbox = logo.getbbox()
            if bbox:
                logo = logo.crop(bbox)
            # Fit cleanly inside 236x104 with generous transparent margin for floating 3D look
            scale = min(236.0 / logo.width, 100.0 / logo.height)
            nw = max(1, int(round(logo.width * scale)))
            nh = max(1, int(round(logo.height * scale)))
            logo = logo.resize((nw, nh), Image.Resampling.LANCZOS)
            ox = (256 - nw) // 2
            oy = (128 - nh) // 2 - 4

            # Subtle dark-red backlit aura + drop shadow for 3D depth separation on Home Menu
            alpha = logo.getchannel("A")
            shadow = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
            shadow_fill = Image.new("RGBA", (nw, nh), (16, 8, 12, 210))
            shadow.paste(shadow_fill, (ox + 2, oy + 3), alpha)
            shadow = shadow.filter(ImageFilter.GaussianBlur(radius=3))

            glow = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
            glow_fill = Image.new("RGBA", (nw, nh), (210, 52, 58, 140))
            glow.paste(glow_fill, (ox, oy), alpha)
            glow = glow.filter(ImageFilter.GaussianBlur(radius=4))

            canvas = Image.alpha_composite(canvas, shadow)
            canvas = Image.alpha_composite(canvas, glow)
            canvas.paste(logo, (ox, oy), logo)

            # Thin stylized Soviet red accent line underneath floating logo (no rectangular frame)
            d = ImageDraw.Draw(canvas)
            line_y = min(118, oy + nh + 7)
            d.line([(56, line_y), (200, line_y)], fill=(215, 58, 62, 235), width=2)
    else:
        d = ImageDraw.Draw(canvas)
        d.text((64, 52), "Z.A.T.O.", fill=(245, 245, 250, 255))
    canvas.save(banner_out)
    print(f"[BANNER] Transparent Floating 3D Emblem -> {banner_out}")

    # 3. 3-second looping Home Menu jingle WAV (22050Hz mono/stereo for bannertool)
    bgm_candidates = [
        raw / "audio" / "intro_op.ogg",
        raw / "audio" / "daily.mp3",
        raw / "audio" / "clouds.mp3",
    ]
    banner_wav = out / "banner_audio.wav"
    src_bgm = next((p for p in bgm_candidates if p.exists()), None)
    if src_bgm:
        cmd = [
            "ffmpeg", "-y", "-v", "error",
            "-ss", "0", "-t", "2.4", "-i", str(src_bgm),
            "-af", "afade=t=in:st=0:d=0.20,afade=t=out:st=1.95:d=0.45",
            "-ar", "16000", "-ac", "1", "-c:a", "pcm_s16le",
            str(banner_wav),
        ]
        subprocess.run(cmd, check=True)
        print(f"[BANNER] Audio (2.4s 16kHz mono) -> {banner_wav} (from {src_bgm.name})")

    # 4. RSF is maintained solely at assets_native/zato.rsf (never overwritten here).
    print("[banner_assets] RSF is maintained solely at assets_native/zato.rsf (skipped generation).")


if __name__ == "__main__":
    main()
