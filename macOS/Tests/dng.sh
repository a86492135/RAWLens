#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
d=$(mktemp -d "${TMPDIR:-/tmp}/RawLens-DNG.XXXXXX")
trap 'rm -rf "$d"' EXIT
python3 Tests/DNGCodecs.py "$d"
clang++ -std=c++17 -O2 -I. PlainSensor.cpp Tests/DNGCodecs.cpp -lz -o "$d/dng"
"$d/dng" "$d"
