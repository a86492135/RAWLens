#!/bin/bash
set -euo pipefail
if [ "$#" -eq 0 ]; then
    echo "Usage: bash macOS/Tests/unpack.sh /path/to/photos/*.ARW" >&2
    exit 2
fi
mac="$(cd "$(dirname "$0")/.." && pwd -P)"
(
    cd "$mac"
    bash compile.sh
    clang++ -std=c++17 -O3 Tests/UnpackBenchmark.cpp .build/libRawLens.a -lz -framework Foundation -framework ImageIO -framework CoreGraphics -o .build/unpack-time
)
exec "$mac/.build/unpack-time" "$@"
