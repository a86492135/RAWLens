#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
bash compile.sh
bash Tests/check-decoders.sh "$@"
python3 Tests/BanyanFixtures.py .build/banyan-dng
for test in BanyanDNG BanyanRows; do
    clang++ -std=c++17 -O2 -DUSE_JPEG -DUSE_ZLIB -DUSE_X3FTOOLS -DRAWLENS_MAC_DECODERS \
      -I../third_party/LibRaw-202611 "Tests/$test.cpp" .build/libraw/libraw.a -lz -o ".build/$test"
done
.build/BanyanDNG .build/banyan-dng/*.dng
.build/BanyanRows
clang++ -std=c++17 -O2 -Wall -Wextra -Werror Tests/SonyTile.cpp -o .build/test-sony-tile
.build/test-sony-tile
if [ -n "${RAWLENS_ARW_FIXTURE:-}" ]; then
    clang++ -std=c++17 -O2 -DUSE_JPEG -DUSE_ZLIB -DUSE_X3FTOOLS -DRAWLENS_MAC_DECODERS \
      -I../third_party/LibRaw-202611 Tests/SonyFallback.cpp .build/libraw/libraw.a -lz -o .build/test-sony-fallback
    .build/test-sony-fallback "$RAWLENS_ARW_FIXTURE"
fi
python3 Tests/make_fixture.py .build/fixtures
cat Detail.h Develop.metal > .build/Develop.metal
clang++ -fobjc-arc -std=c++17 Tests/check.mm .build/libRawLens.a -lz -framework Foundation -framework Metal -framework CoreGraphics -framework CoreImage -o .build/check
native=(.build/fixtures/*.dng)
for path in "$@"; do
  case "$path" in
    *.[Nn][Ee][Ff]|*.[Cc][Rr]3) ;;
    *) native+=("$path") ;;
  esac
done
.build/check "${native[@]}"
swiftc -swift-version 5 -target arm64-apple-macos13.0 -module-cache-path .build/modules -import-objc-header Bridge.h Photos.swift Ratings.swift Tests/Workflow.swift .build/libRawLens.a -lc++ -lz -framework Metal -o .build/workflow
.build/workflow "$@"
swiftc -swift-version 5 -target arm64-apple-macos13.0 -O -module-cache-path .build/modules Viewer.swift Tests/Geometry.swift -o .build/geometry
.build/geometry
swiftc -swift-version 5 -target arm64-apple-macos13.0 -module-cache-path .build/modules Updates.swift Tests/UpdateChecks.swift -o .build/update-checks
.build/update-checks
swiftc -swift-version 5 -target arm64-apple-macos13.0 -module-cache-path .build/modules -import-objc-header Bridge.h Photos.swift Ratings.swift Viewer.swift CardCopy.swift Session.swift Tests/RatingTests.swift .build/libRawLens.a -lc++ -lz -framework Metal -o .build/ratings
.build/ratings
swiftc -swift-version 5 -target arm64-apple-macos13.0 -module-cache-path .build/modules -import-objc-header Bridge.h Photos.swift Ratings.swift Viewer.swift CardCopy.swift Session.swift Tests/LargeFolders.swift .build/libRawLens.a -lc++ -lz -framework Metal -o .build/large-folders
.build/large-folders
clang++ -std=c++17 -O2 -DUSE_JPEG -DUSE_ZLIB -DUSE_X3FTOOLS -DRAWLENS_MAC_DECODERS -I../third_party/LibRaw-202611 Tests/Focus.cpp .build/libraw/libraw.a -lz -o .build/focus
.build/focus
bash Tests/series.sh --compile-only
echo "PASS local series CLI build"
