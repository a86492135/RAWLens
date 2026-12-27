#!/bin/bash
# Run with no flags on a logged-in desktop, or build and run in separate sessions.
set -euo pipefail
mode=all
case "${1:-}" in
    --compile-only|--native-only|--run-native|--gui-only) mode=$1;shift;;
    --*) echo "Unknown mode $1" >&2;exit 2;;
esac
paths=()
for path in "$@"; do
    case "$path" in
        /*) paths+=("$path");;
        *) paths+=("$PWD/$path");;
    esac
done
cd "$(dirname "$0")/.."
export MACOSX_DEPLOYMENT_TARGET=13.0
native=(Focus SonyTile BanyanNikon BanyanCanon BanyanHE)
if [[ "$mode" != --gui-only && "$mode" != --run-native ]]; then
    bash compile.sh
    python3 Tests/make_fixture.py .build/fixtures
    python3 Tests/quality-fixtures.py .build/quality-fixtures
    cat Detail.h Develop.metal > .build/Develop.metal
    bash Tests/check-decoders.sh --compile-only
    python3 Tests/DNGCodecs.py .build/dng-fixtures --metal
    clang++ -std=c++17 -O2 -I. Tests/DNGCodecs.cpp .build/libRawLens.a -lz -o .build/dng-codecs
    for test in "${native[@]}" SonyFallback; do
        clang++ -std=c++17 -O2 "Tests/$test.cpp" -o ".build/$test"
    done
    link=(.build/libRawLens.a -lz -framework Foundation -framework CoreGraphics -framework Metal -framework ImageIO -framework CoreImage)
    objc=(clang++ -fobjc-arc -std=c++17 -O2)
    "${objc[@]}" Tests/DNGMetal.mm "${link[@]}" -o .build/dng-metal
    "${objc[@]}" Tests/check.mm "${link[@]}" -o .build/check
    "${objc[@]}" -DQUALITY_CLI Tests/QualityLab.mm "${link[@]}" -o .build/quality
    "${objc[@]}" Tests/LocalSeries.mm "${link[@]}" -o .build/series
    swift=(swiftc -swift-version 5 -target arm64-apple-macos13.0 -module-cache-path .build/modules)
    "${swift[@]}" -O Viewer.swift Tests/Geometry.swift -o .build/geometry
    "${swift[@]}" Updates.swift Tests/UpdateChecks.swift -o .build/update-checks
    bridge=(-import-objc-header Bridge.h Photos.swift Ratings.swift)
    "${swift[@]}" "${bridge[@]}" Tests/Workflow.swift "${link[@]}" -lc++ -o .build/workflow
    bridge+=(Viewer.swift CardCopy.swift Session.swift)
    "${swift[@]}" "${bridge[@]}" Tests/RatingTests.swift "${link[@]}" -lc++ -o .build/ratings
    "${swift[@]}" "${bridge[@]}" Tests/LargeFolders.swift "${link[@]}" -lc++ -o .build/large-folders
fi
if [[ "$mode" == --compile-only ]]; then exit 0; fi
if [[ "$mode" != --gui-only ]]; then
    for test in "${native[@]}"; do ".build/$test"; done
    .build/dng-codecs .build/dng-fixtures
    .build/decoders --fixtures ".build/fixtures/测试 01.dng" ${paths[@]+"${paths[@]}"}
    for path in ${paths[@]+"${paths[@]}"}; do
        case "$path" in *.[Aa][Rr][Ww]) .build/SonyFallback "$path";; esac
    done
    .build/geometry
    .build/update-checks
    .build/large-folders
fi
if [[ "$mode" == --native-only || "$mode" == --run-native ]]; then exit 0; fi
.build/check ${paths[@]+"${paths[@]}"}
.build/workflow ${paths[@]+"${paths[@]}"}
.build/ratings
.build/dng-metal .build
.build/quality .build/quality-fixtures
