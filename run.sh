#!/usr/bin/env bash
# run.sh — build (if needed) and run NITRO KART inside the project devshell.
set -euo pipefail
cd "$(dirname "$0")"

if ! command -v cmake >/dev/null 2>&1; then
  exec nix develop --no-write-lock-file -c ./run.sh "$@"
fi

# Rebuild when sources are newer than the binary
if [ -d build ] && [ -x build/nitro-kart ]; then
  if find src shaders CMakeLists.txt -newer build/nitro-kart | grep -q .; then
    echo "[run.sh] sources changed -> rebuilding"
    cmake --build build
  fi
elif [ ! -x build/nitro-kart ]; then
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
  cmake --build build
fi

exec ./build/nitro-kart "$@"