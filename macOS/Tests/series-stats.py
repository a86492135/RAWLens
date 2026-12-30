"""Summarize complete, comparable 'long' runs without dropping slow frames."""
import csv
import math
import statistics
import sys
from pathlib import Path


def read(path):
    lines = Path(path).read_text(encoding="utf-8").splitlines()
    if not lines or lines[-1] != "# PASS":
        raise ValueError(f"{path}: missing final PASS")
    rows = list(csv.DictReader((x for x in lines if not x.startswith("#")), delimiter="\t"))
    warm = [r for r in rows if r["pass"] == "0"]
    ids = [f"frame-{i+1:03d}" for i in range(len(warm))]
    if not ids or len(rows) != 33 * len(ids):
        raise ValueError(f"{path}: expected one warm-up and 32 full passes")
    keys = ("name", "decoder", "width", "height", "encoding")
    layout = {r["name"]: tuple(r[k] for k in keys) for r in warm}
    for i, row in enumerate(rows):
        p, j = divmod(i, len(ids))
        name = ids[-1-j] if p > 0 and p % 2 == 0 else ids[j]
        if int(row["pass"]) != p or row["name"] != name or tuple(row[k] for k in keys) != layout.get(name):
            raise ValueError(f"{path}: input or order changed at frame {i+1}")
        for key in ("wall", "unpack"):
            n = float(row[key].split()[0])
            if not math.isfinite(n) or n < 0:
                raise ValueError(f"{path}: invalid {key}")
            row[key] = n
    return layout, rows[len(ids):]


def summarize(paths):
    identity = None
    runs = []
    for path in paths:
        layout, rows = read(path)
        if identity is not None and identity != layout:
            raise ValueError("Supply only runs with the same input layout and decoder")
        identity = layout
        runs.append(rows)
    print("stage    frames   p50    p95    p99    max    first8   last8    >100ms")
    for key in ("unpack", "wall"):
        values = sorted(r[key] for run in runs for r in run)
        n = len(values)
        early = statistics.median(r[key] for run in runs for r in run[:len(run)//4])
        late = statistics.median(r[key] for run in runs for r in run[-(len(run)//4):])
        print(f"{key:7} {n:7} {statistics.median(values):6.2f} {values[(95*n-1)//100]:6.2f} "
              f"{values[(99*n-1)//100]:6.2f} {values[-1]:7.2f} {early:7.2f} {late:7.2f} "
              f"{sum(v > 100 for v in values):8}")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("Usage: python3 Tests/series-stats.py long-1.tsv [long-2.tsv ...]")
    try:
        summarize(sys.argv[1:])
    except (OSError, ValueError, KeyError, IndexError, AttributeError, csv.Error) as error:
        sys.exit(str(error))
