#!/usr/bin/env bash
# run.sh — build (via nix, cached) and run NITRO KART.
#
# Uses the flake derivation so the binary is fully self-contained
# (patched interpreter + rpath into the nix store). Also sets up
# Vulkan ICD/layer discovery for this machine.
set -euo pipefail
cd "$(dirname "$0")"

# Vulkan ICD discovery (NixOS keeps them under /run/opengl-driver)
if [ -d /run/opengl-driver/share/vulkan/icd.d ]; then
  export VK_ICD_FILENAMES="$(ls /run/opengl-driver/share/vulkan/icd.d/*.json 2>/dev/null | tr '\n' ':' | sed 's/:$//')"
fi
# Validation layers (for --validate)
if [ -d /run/current-system/sw/share/vulkan/explicit_layer.d ]; then
  export VK_LAYER_PATH="/run/current-system/sw/share/vulkan/explicit_layer.d:${VK_LAYER_PATH:-}"
fi

if command -v nix >/dev/null 2>&1; then
  nix build --no-write-lock-file
  exec ./result/bin/nitro-kart "$@"
else
  # non-nix fallback: assume toolchain on PATH
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
  cmake --build build
  exec ./build/nitro-kart "$@"
fi