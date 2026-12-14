#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
mkdir -p dist
log=$PWD/dist/gate2.log
root=$PWD
set +e
(
    set -e
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    g++ -std=c++17 -O2 -DNDEBUG -pthread -Itools/vm_headless_test/stubs -Isource_engine/include \
        tools/vm_headless_test/main.cpp source_engine/src/{script_vm,string_table,util,font,renderer,op_subtitles,poem_overlay}.cpp -o "$tmp/test"
    g++ -std=c++17 -O2 -Itools/vm_headless_test/stubs -Isource_engine/include \
        tools/vm_headless_test/audio_probe.cpp -o "$tmp/probe"
    probe="$root/dist/azahar-v3-audio-probe.log"
    sha256sum source_engine/src/audio_engine.cpp > "$probe"
    "$tmp/probe" >> "$probe"
    tail -1 "$probe"
    cd "$tmp"
    ln -s "$root/baked_romfs" romfs:
    ./test "$root/baked_romfs"
    ./test "$root/baked_romfs" cold
) >"$log" 2>&1
exit_code=$?
echo "exit_code=${exit_code:-0}" >>"$log"
cat "$log"
exit "${exit_code:-0}"
