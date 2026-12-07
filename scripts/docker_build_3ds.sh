#!/usr/bin/env bash
set -euo pipefail

export PATH="/work/tools/linux_bin:/opt/devkitpro/tools/bin:/opt/devkitpro/devkitARM/bin:$PATH"
if [ -d /work/tools/linux_bin ]; then
    chmod +x /work/tools/linux_bin/* 2>/dev/null || true
fi

cd /work

echo "=== [1/4] Parallel-compiling .t3s -> .t3x (ETC1/ETC1A4 hardware textures) ==="
compile_stage() {
    local stage="$1" outdir="$2"
    mkdir -p "$outdir"
    find "$stage" -maxdepth 1 -name '*.t3s' -printf '%f\n' | \
        STAGE="$stage" OUTDIR="$outdir" xargs -P "$(nproc)" -I {} bash -c '
            base="${1%.t3s}"
            out="$OUTDIR/${base}.t3x"
            if [ ! -f "$out" ] || [ "$STAGE/$1" -nt "$out" ] || [ "$STAGE/${base}.png" -nt "$out" ]; then
                (cd "$STAGE" && tex3ds -i "$1" -o "$out")
            fi
        ' _ {}
}
compile_stage /work/baked_romfs/tex_stage   /work/baked_romfs/tex
compile_stage /work/baked_romfs/thumb_stage /work/baked_romfs/thumb
# Font atlas sheets live directly in baked_romfs/font/ alongside font.bin.
find /work/baked_romfs/font -maxdepth 1 -name '*.t3s' -printf '%f\n' | \
    xargs -P "$(nproc)" -I {} bash -c '
        base="${1%.t3s}"
        out="/work/baked_romfs/font/${base}.t3x"
        if [ ! -f "$out" ] || [ "/work/baked_romfs/font/$1" -nt "$out" ] || [ "/work/baked_romfs/font/${base}.png" -nt "$out" ]; then
            (cd /work/baked_romfs/font && tex3ds -i "$1" -o "$out")
        fi
    ' _ {}

TEX_COUNT=$(ls -1 /work/baked_romfs/tex/*.t3x 2>/dev/null | wc -l)
THUMB_COUNT=$(ls -1 /work/baked_romfs/thumb/*.t3x 2>/dev/null | wc -l)
echo "Ready: ${TEX_COUNT} textures, ${THUMB_COUNT} thumbs, font atlas sheets compiled."

# Prepare clean RomFS staging directory
mkdir -p /work/dist/romfs
cp -f /work/baked_romfs/script.zbin /work/dist/romfs/
cp -f /work/baked_romfs/*.zstr /work/dist/romfs/
cp -f /work/baked_romfs/tex_info.bin /work/dist/romfs/
rm -rf /work/dist/romfs/tex /work/dist/romfs/snd /work/dist/romfs/thumb /work/dist/romfs/font /work/dist/romfs/vid
ln -s /work/baked_romfs/tex /work/dist/romfs/tex
ln -s /work/baked_romfs/thumb /work/dist/romfs/thumb
if [ -d /work/baked_romfs/snd ]; then
    ln -s /work/baked_romfs/snd /work/dist/romfs/snd
fi
if [ -d /work/baked_romfs/vid ]; then
    ln -s /work/baked_romfs/vid /work/dist/romfs/vid
fi
mkdir -p /work/dist/romfs/font
if [ -f /work/baked_romfs/font/font.bin ]; then
    cp -f /work/baked_romfs/font/font.bin /work/dist/romfs/font/
fi
if compgen -G '/work/baked_romfs/font/*.t3x' > /dev/null; then
    cp -f /work/baked_romfs/font/*.t3x /work/dist/romfs/font/
fi

echo "=== [2/4] Compiling 3DS Native C++17 Engine (.elf + .3dsx + .smdh) ==="
make -C /work/source_engine ROMFS=/work/dist/romfs -j"$(nproc)"
cp -f /work/source_engine/zato-3ds.3dsx /work/dist/zato-3ds.3dsx
cp -f /work/source_engine/zato-3ds.elf  /work/dist/zato-3ds.elf
# Keep a full-symbol copy for local addr2line debugging, then strip the shipped ELF.
cp -f /work/dist/zato-3ds.elf /work/dist/zato-3ds.debug.elf
/opt/devkitpro/devkitARM/bin/arm-none-eabi-strip --strip-all /work/dist/zato-3ds.elf
if [ -f /work/source_engine/zato-3ds.smdh ]; then
    cp -f /work/source_engine/zato-3ds.smdh /work/dist/zato-3ds.smdh
fi

echo "=== [3/4] Packaging Home Menu Banner & CIA ==="
if command -v bannertool >/dev/null 2>&1 && command -v makerom >/dev/null 2>&1; then
    if [ -f /work/assets_native/banner_3d.cgfx ]; then
        echo "[banner] 3D CGFX banner: assets_native/banner_3d.cgfx"
        bannertool makebanner \
            -ci /work/assets_native/banner_3d.cgfx \
            -a /work/assets_native/banner_audio.wav \
            -o /work/dist/banner.bnr
    else
        echo "[banner] banner_3d.cgfx missing; falling back to 2D PNG banner"
        bannertool makebanner \
            -i /work/assets_native/banner.png \
            -a /work/assets_native/banner_audio.wav \
            -o /work/dist/banner.bnr
    fi
    BANNER_BYTES=$(stat -c %s /work/dist/banner.bnr)
    echo "[banner] dist/banner.bnr = ${BANNER_BYTES} bytes (safe HOME menu cap 262144)"
    if [ "${BANNER_BYTES}" -gt 262144 ]; then
        echo "[ERROR] banner.bnr (${BANNER_BYTES} B) exceeds safe 256 KB HOME menu limit!"
        exit 1
    fi
    bannertool makesmdh \
        -s "Z.A.T.O." \
        -l "Z.A.T.O. // I Love the World" \
        -p "FERRY // NOPANAMAMAN (3DS: starrim)" \
        -scs "Z.A.T.O." \
        -scl "Z.A.T.O. // 我爱这世界及其万物" \
        -scp "FERRY // NOPANAMAMAN (3DS移植: starrim)" \
        -f visible,allow3d,savedata,recordusage,new3ds \
        -r regionfree \
        -i /work/assets_native/icon.png \
        -o /work/dist/icon.smdh
    if makerom -f cia \
        -o /work/dist/zato-3ds.cia \
        -DAPP_ENCRYPTED=false \
        -rsf /work/assets_native/zato.rsf \
        -target t \
        -exefslogo \
        -elf /work/dist/zato-3ds.elf \
        -icon /work/dist/icon.smdh \
        -banner /work/dist/banner.bnr \
        -romfs /work/dist/romfs 2>/dev/null; then
        echo "=== [4/4] CIA BUILT SUCCESSFULLY: /work/dist/zato-3ds.cia ==="
    else
        echo "[NOTE] Container makerom skipped (GLIBC); run scripts/pack_cia_win.py on Windows for CIA."
    fi
else
    echo "[NOTE] bannertool/makerom unavailable; .3dsx built cleanly at /work/dist/zato-3ds.3dsx"
fi

ls -lh /work/dist/
