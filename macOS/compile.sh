#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export MACOSX_DEPLOYMENT_TARGET=13.0
mkdir -p .build
objects=()
sources=(common.cpp raw_engine.cpp NativePlane.mm CanonPlane.cpp Bridge.mm Metal.mm PlainSensor.cpp)
for f in "${sources[@]}"; do
  obj=".build/${f%.*}.o"
  clang++ -fobjc-arc -std=c++17 -O3 -Wno-deprecated-declarations -c "$f" -o "$obj"
  objects+=("$obj")
done
# Only object files in this build belong in the archive.
libtool -static -o .build/libRawLens.a "${objects[@]}"
