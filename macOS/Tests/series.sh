#!/bin/bash
set -euo pipefail
if [ "$#" -eq 0 ]; then
    echo "Usage: bash macOS/Tests/series.sh /absolute/path/to/photos/*.ARW" >&2
    exit 2
fi
paths=()
for p in "$@"; do
    case "$p" in
        /*) paths+=("$p");;
        *) paths+=("$PWD/$p");;
    esac
done
cd "$(dirname "$0")/.."
if [ "${1:-}" != "--compile-only" ]; then bash compile.sh;fi
export MACOSX_DEPLOYMENT_TARGET=13.0
cat Detail.h Develop.metal > .build/Develop.metal
clang++ -std=c++17 -fobjc-arc -O3 Tests/LocalSeries.mm .build/libRawLens.a -lz \
  -framework Metal -framework ImageIO -framework CoreImage -framework CoreGraphics -framework Foundation -o .build/series
if [ "${1:-}" != "--compile-only" ]; then .build/series "${paths[@]}";fi
