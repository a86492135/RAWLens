#!/bin/bash
# Run from a logged-in macOS desktop with a Metal device.
set -euo pipefail
cd "$(dirname "$0")/.."
export MACOSX_DEPLOYMENT_TARGET=13.0
bash compile.sh
qa=$(mktemp -d "$PWD/.build/quality.XXXXXXXX")
trap 'rm -rf "$qa"' EXIT
cat Detail.h Develop.metal > "$qa/Develop.metal"
clang++ -std=c++17 -fobjc-arc -O2 -DQUALITY_CLI Tests/QualityLab.mm .build/libRawLens.a \
  -lz -framework Metal -framework ImageIO -framework CoreImage -framework CoreGraphics -framework Foundation -o "$qa/compare"
python3 Tests/quality-fixtures.py "$qa/fixtures"
"$qa/compare" "$qa/fixtures"
