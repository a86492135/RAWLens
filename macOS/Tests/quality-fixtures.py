"""Generate deterministic synthetic Bayer targets for QualityLab.mm.

Run python3 Tests/quality-fixtures.py "$temporary_directory/quality".
Only the Python standard library is needed. Use a fresh directory on the Mac.
These are stress patterns, not measurements of any specific camera.
"""
from array import array
from math import erf, pi, sqrt, sin
from pathlib import Path
from random import Random
import struct
import sys

W, H, BLACK, WHITE = 1536, 1024, 64, 16383
AS_SHOT = (0.5, 1.0, 2 / 3)
SLOPES = (0.137, -0.323, 0.719, -0.957)
COLORS = ((1, .16, .12), (.15, 1, .23), (.24, .18, 1),
          (.12, .91, 1), (1, .14, .83), (1, .82, .10))


def header(iso):
    # Same single-strip little-endian layout and camera matrix as make_fixture.py.
    tags = {}

    def put(key, kind, values):
        if kind == 2:
            values = values.encode('ascii') + b'\0'
        if isinstance(values, int):
            values = [values]
        fmt = {1: 'B', 2: 'B', 3: 'H', 4: 'I', 5: 'I', 10: 'i'}[kind]
        raw = struct.pack('<' + fmt * len(values), *values)
        tags[key] = (kind, len(values) // (2 if kind in (5, 10) else 1), raw)

    for key, val in [(256, W), (257, H), (273, 0), (278, H), (279, W * H * 2), (34665, 0), (50717, WHITE)]:
        put(key, 4, val)
    for key, val in [(258, 16), (259, 1), (262, 32803), (274, 1), (277, 1), (284, 1),
                     (33421, [2, 2]), (50711, 1), (50714, BLACK), (50778, 21)]:
        put(key, 3, val)
    put(271, 2, 'RawLens')
    put(272, 2, 'Test Camera')
    put(50708, 2, 'RawLens Test Camera')
    put(33422, 1, [0, 1, 1, 2])
    put(50706, 1, [1, 4, 0, 0])
    put(50707, 1, [1, 1, 0, 0])
    put(50710, 1, [0, 1, 2])
    matrix = [32404, -15371, -4985, -9693, 18760, 415, 556, -2040, 10572]
    put(50721, 10, [v for x in matrix for v in (x, 10000)])
    put(50728, 5, [1, 2, 1, 1, 2, 3])
    start = 14 + 12 * len(tags)
    # Store PhotographicSensitivity from the Exif sub-IFD.
    offset = start + sum(len(b) + len(b) % 2 for t, n, b in tags.values() if len(b) > 4)
    exif = struct.pack('<HHHIII', 1, 34855, 3, 1, iso, 0)
    put(34665, 4, offset)
    put(273, 4, offset + len(exif))
    out = b'II*\0' + struct.pack('<IH', 8, len(tags))
    extra = b''
    for key, (kind, count, raw) in sorted(tags.items()):
        out += struct.pack('<HHI', key, kind, count)
        if len(raw) <= 4:
            out += raw.ljust(4, b'\0')
        else:
            out += struct.pack('<I', start + len(extra))
            extra += raw + b'\0' * (len(raw) % 2)
    return out + b'\0' * 4 + extra + exif


def scene(x, y, channel, amplitude):
    if y >= 512:
        # Three fine spatial frequencies and a low-frequency reference,
        # each projected along horizontal, vertical and both diagonal axes.
        row, col = (y - 512) // 128, x // 384
        k = ((6, 18, 24, 33) if row < 2 else (4, 13, 17, 23))[col]
        return 2450 + amplitude * sin(2 * pi * k * (x, y, x + y, x - y)[row] / 96)
    if x < 512:
        return 490 if x < 256 else 3250
    if x < 1024:
        slope = SLOPES[y // 128]
        d = (x - 768 - slope * ((y % 128) - 63.5)) / sqrt(1 + slope * slope)
        return 2690 + 2010 * erf(d / (sqrt(2) * .62))
    if y < 256:
        return 4800 * COLORS[(x - 1024) * 6 // 512][channel]
    # Green reaches sensor clipping before the other two channels.
    return 8700 + ((x - 1024) // 32) * 750


def write(path, iso, weak=False):
    # Independent noise and half the modulation for the low-contrast test.
    rng = Random((6737 if weak else 3371) + iso)
    amplitude = 255 if weak else 510
    with path.open('xb') as f:
        f.write(header(iso))
        for y in range(H):
            row = array('H')
            for x in range(W):
                c = (x & 1) + (y & 1)
                signal = scene(x, y, c, amplitude) * AS_SHOT[c]
                if iso > 100:
                    # Synthetic read + signal-dependent noise in sensor units.
                    signal += rng.gauss(0, sqrt((iso / 100) * (2 + signal * .072)))
                row.append(max(0, min(WHITE, round(signal) + BLACK)))
            if sys.byteorder != 'little':
                row.byteswap()
            row.tofile(f)


if __name__ == '__main__':
    output = Path(sys.argv[1]).resolve()
    if Path('/Volumes') in (output,) + tuple(output.parents):
        raise SystemExit('Use a fresh directory on the Mac, outside /Volumes.')
    output.mkdir(parents=True, exist_ok=True)
    for speed, weak in ((100, False), (3200, False), (12800, False), (12800, True)):
        target = output / f'RLQuality-{"Weak-" if weak else ""}{speed}.dng'
        if target.exists():
            import tempfile
            import filecmp
            with tempfile.TemporaryDirectory(dir=output) as scratch:
                candidate = Path(scratch) / target.name
                write(candidate, speed, weak)
                if not filecmp.cmp(candidate, target, shallow=False):
                    raise SystemExit(f'Existing data differs from fixture: {target}')
        else:
            write(target, speed, weak)
