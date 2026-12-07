#!/usr/bin/env python3
"""Generate native 3DS Home Menu assets (48x48 SMDH icon, 256x128 banner, 3s BGM WAV, RSF)."""
import subprocess
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

RSF_TEMPLATE = """BasicInfo:
  Title                   : "Z.A.T.O."
  CompanyCode             : "00"
  ProductCode             : "CTR-P-ZATO"
  ContentType             : Application
  Logo                    : Nintendo

TitleInfo:
  UniqueId                : 0xF5A41
  Category                : Application

Option:
  UseOnSD                 : true
  EnableCompress          : true
  FreeProductCode         : true
  EnableCrypt             : false
  MediaFootPadding        : true

AccessControlInfo:
  CoreVersion                   : 2
  DescVersion                   : 2
  ReleaseKernelMajor            : "02"
  ReleaseKernelMinor            : "33"
  UseExtSaveData                : false
  FileSystemAccess:
   - DirectSdmc
  IORegisterMapping:
   - 1ff50000-1ff57fff
   - 1ff70000-1ff77fff
  MemoryMapping:
   - 1f000000-1f5fffff:r
  MemoryType                    : Application
  SystemMode                    : 64MB
  SystemModeExt                 : 124MB
  CpuSpeed                      : 804MHz
  EnableL2Cache                 : true
  IdealProcessor                : 0
  AffinityMask                  : 1
  Priority                      : 16
  MaxCpu                        : 0x9E
  HandleTableSize               : 0x200
  DisableDebug                  : false
  EnableForceDebug              : false
  CanWriteSharedPage            : false
  CanUsePrivilegedPriority      : false
  CanUseNonAlphabetAndNumber    : false
  PermitMainFunctionArgument    : false
  CanShareDeviceMemory          : false
  RunnableOnSleep               : false
  SpecialMemoryArrange          : false
  ServiceAccessControl:
   - APT:U
   - cfg:u
   - dsp::DSP
   - fs:USER
   - gsp::Gpu
   - hid:USER
   - ndm:u
   - ptm:u
  SystemCallAccess:
    ControlMemory: 1
    QueryMemory: 2
    ExitProcess: 3
    GetProcessAffinityMask: 4
    SetProcessAffinityMask: 5
    GetProcessIdealProcessor: 6
    SetProcessIdealProcessor: 7
    CreateThread: 8
    ExitThread: 9
    SleepThread: 10
    GetThreadPriority: 11
    SetThreadPriority: 12
    GetThreadAffinityMask: 13
    SetThreadAffinityMask: 14
    GetThreadIdealProcessor: 15
    SetThreadIdealProcessor: 16
    GetCurrentProcessorNumber: 17
    Run: 18
    CreateMutex: 19
    ReleaseMutex: 20
    CreateSemaphore: 21
    ReleaseSemaphore: 22
    CreateEvent: 23
    SignalEvent: 24
    ClearEvent: 25
    CreateTimer: 26
    SetTimer: 27
    CancelTimer: 28
    ClearTimer: 29
    CreateMemoryBlock: 30
    MapMemoryBlock: 31
    UnmapMemoryBlock: 32
    CreateAddressArbiter: 33
    ArbitrateAddress: 34
    CloseHandle: 35
    WaitSynchronization1: 36
    WaitSynchronizationN: 37
    SignalAndWait: 38
    DuplicateHandle: 39
    GetSystemTick: 40
    GetHandleInfo: 41
    GetSystemInfo: 42
    GetProcessInfo: 43
    GetThreadInfo: 44
    ConnectToPort: 45
    SendSyncRequest1: 46
    SendSyncRequest2: 47
    SendSyncRequest3: 48
    SendSyncRequest4: 49
    SendSyncRequest: 50
    OpenProcess: 51
    OpenThread: 52
    GetProcessId: 53
    GetProcessIdOfThread: 54
    GetThreadId: 55
    GetResourceLimit: 56
    GetResourceLimitLimitValues: 57
    GetResourceLimitCurrentValues: 58
    GetThreadContext: 59
    Break: 60
    OutputDebugString: 61
    ControlPerformanceCounter: 62
    InvalidateProcessDataCache: 82
    StoreProcessDataCache: 83
    FlushProcessDataCache: 84

SystemControlInfo:
  SaveDataSize: 1M
  RemasterVersion: 1
  StackSize: 0x40000
  Dependency:
    cfg: 0x0004013000001702L
    dsp: 0x0004013000001A02L
    gsp: 0x0004013000001C02L
    hid: 0x0004013000001D02L
    ptm: 0x0004013000002202L
"""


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

    # 4. Write RSF for makerom CIA packaging (New 3DS 804MHz + L2 + 124MB enabled)
    rsf_out = out / "zato.rsf"
    rsf_out.write_text(RSF_TEMPLATE, encoding="utf-8")
    print(f"[BANNER] RSF -> {rsf_out}")


if __name__ == "__main__":
    main()
