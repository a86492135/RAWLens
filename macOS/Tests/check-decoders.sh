#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
clang++ -std=c++17 -O2 Tests/Decoders.cpp .build/libRawLens.a -lz -framework Foundation -framework ImageIO -framework CoreGraphics -o .build/decoders
if [[ "${1:-}" != "--compile-only" ]]; then .build/decoders "$@"; fi
