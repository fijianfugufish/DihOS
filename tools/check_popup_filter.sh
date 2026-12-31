#!/usr/bin/env bash
# Compile only. Never stage or sign the experimental pipeline.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $(uname -m) == aarch64 ]] || { echo "Use ARM64 WSL" >&2; exit 1; }
tool="${MESART_MESA_BUILD:-$HOME/mesart-mesa-host}/mesart_host/mesart_glsl_to_ir3"
out=build/phase7-filter
mkdir -p "$out"
for name in compositor_textured popup_filter; do
    "$tool" mesart/host/samples/compositor_textured.vert "mesart/host/samples/$name.frag" \
        "$out/$name.vert.mir3" "$out/$name.frag.mir3" "$out/$name.mpip"
done
for stage in vert frag; do
    cmp "$out/compositor_textured.$stage.mir3" "OS/MesaRuntime/shaders/compositor_textured.$stage.mir3"
done
cmp "$out/compositor_textured.mpip" OS/MesaRuntime/pipelines/compositor_textured.mpip
cmp "$out/compositor_textured.vert.mir3" "$out/popup_filter.vert.mir3"
echo "Baseline matches repository runtime. Candidate remains unsigned in $out."
