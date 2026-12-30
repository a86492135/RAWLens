#!/bin/bash
# RawLens for macOS • GPL-3.0-only
set -euo pipefail
usage() {
    cat >&2 <<'TXT'
Usage from macOS:
  bash Tests/series-matrix.sh [--no-build] SUITE [m|seq|keep|all] [RUNS]
  bash Tests/series-matrix.sh [--no-build] --files m RUNS Z8 Z8HE Z9HE R6 R5C SONY
  bash Tests/series-matrix.sh [--no-build] --files seq|keep RUNS ARW1 ARW2 ARW3 ARW4 ARW5
  bash Tests/series-matrix.sh [--no-build] --files long RUNS FILE [FILE ...]
  bash Tests/series-matrix.sh --compile-only
See Tests/Series.md for input aliases and timing conventions.
TXT
    exit 1
}
[ "$#" -ge 1 ] || usage
build=yes
case "$1" in
    --compile-only) [ "$#" -eq 1 ] || usage; build=only;shift;;
    --no-build) build=no;shift;;
esac
if [ "$build" != only ];then
    [ "$#" -ge 1 ] || usage
    if [ "$1" = --files ];then
        [ "$#" -ge 3 ] || usage
        mode=$2
        runs=$3
        shift 3
        case "$mode" in
            m) [ "$#" -eq 6 ] || usage; mixed=("$@");;
            seq|keep) [ "$#" -eq 5 ] || usage; burst=("$@");;
            long) [ "$#" -ge 1 ] || usage; burst=("$@");;
            *) usage;;
        esac
    else
        [ "$#" -le 3 ] && [ -d "$1" ] || usage
        mode=${2:-all}
        runs=${3:-8}
        mixed=("$1"/inputs/{Z8.NEF,Z8HE.NEF,Z9HE.NEF,R6.CR3,R5C.CR3,DSC07926.ARW})
        burst=("$1"/batch/DSC065{38,39,40,41,42}.ARW)
    fi
    case "$mode" in
        m|seq|keep) modes=("$mode");;
        all) modes=(m seq keep);;
        *) usage;;
    esac
    [[ "$runs" =~ ^[1-9][0-9]?[0-9]?$ ]] || usage
fi
mac=$(cd "$(dirname "$0")/.." && pwd -P)
if [ "$build" != no ];then
    (
        cd "$mac"
        bash compile.sh
        export MACOSX_DEPLOYMENT_TARGET=13.0
        cat Detail.h Develop.metal >.build/Develop.metal
        clang++ -std=c++17 -fobjc-arc -O3 Tests/Series.mm .build/libRawLens.a \
            -framework Foundation -framework Metal -framework ImageIO \
            -framework CoreImage -framework CoreGraphics -lz -o .build/series-matrix
    )
fi
[ "$build" != only ] || exit 0
binary="$mac/.build/series-matrix"
if [ ! -x "$binary" ] || [ ! -f "$mac/.build/Develop.metal" ];then
    echo "Compile this version first with --compile-only." >&2
    exit 1
fi
# Use the invoking working directory for relative input paths. Never write
# next to a photo, or reuse a previous run directory.
for test in "${modes[@]}";do
    if [ "$test" = m ];then paths=("${mixed[@]}");else paths=("${burst[@]}");fi
    for file in "${paths[@]}";do
        if [ ! -f "$file" ] || [ ! -r "$file" ];then
            echo "Missing or unreadable input in $test." >&2
            exit 1
        fi
    done
done
umask 077
results=$(mktemp -d "$mac/.build/series-runs.XXXXXX")
printf 'macOS/.build/%s\n' "${results##*/}"
for ((i=1;i<=runs;i++));do
    for test in "${modes[@]}";do
        if [ "$test" = m ];then paths=("${mixed[@]}");else paths=("${burst[@]}");fi
        log="$results/$test-$i.tsv"
        "$binary" "$test" "${paths[@]}" >"$log.partial"
        mv "$log.partial" "$log"
    done
done
