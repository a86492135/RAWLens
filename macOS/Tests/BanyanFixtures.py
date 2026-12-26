"""Generate small uncompressed CFA DNGs in a temporary local test directory."""
from pathlib import Path
from struct import pack
import sys


def make(path, bits, width, big=False, multi=False, nonlinear=False):
    height = 166
    byte_order = '>' if big else '<'
    maximum = (1 << bits) - 1
    row_bytes = (bits * width + 7) // 8
    block = 29 if multi else height
    sizes = [row_bytes * min(block, height - y) for y in range(0, height, block)]
    tags = {}

    def encode(fmt, *values):
        return pack(byte_order + fmt, *values)

    def tag(key, kind, values):
        if kind == 2:
            values = values.encode('ascii') + b'\0'
        if isinstance(values, int):
            values = [values]
        fmt = {1: 'B', 2: 'B', 3: 'H', 4: 'I', 5: 'I', 10: 'i'}[kind]
        tags[key] = kind, len(values) // (2 if kind in (5, 10) else 1), encode(fmt*len(values), *values)

    for key, value in [(256, width), (257, height), (273, [0]*len(sizes)), (278, block),
                       (279, sizes), (50717, maximum)]:
        tag(key, 4, value)
    for key, value in [(258, bits), (259, 1), (262, 32803), (274, 1), (277, 1), (284, 1),
                       (33421, [2, 2]), (50711, 1), (50714, 64), (50778, 21)]:
        tag(key, 3, value)
    for key, name in [(271, 'RawLens'), (272, 'Banyan'), (50708, 'RawLens Banyan')]:
        tag(key, 2, name)
    tag(33422, 1, [0, 1, 1, 2])
    tag(50706, 1, [1, 4, 0, 0])
    tag(50707, 1, [1, 1, 0, 0])
    tag(50710, 1, [0, 1, 2])
    tag(50721, 10, [a for x in [32404, -15371, -4985, -9693, 18760, 415, 556, -2040, 10572]
                     for a in (x, 10000)])
    tag(50728, 5, [1, 2, 1, 1, 2, 3])
    if nonlinear:
        tag(50712, 3, [v*v // maximum for v in range(maximum+1)])
    start = 14 + 12*len(tags)
    offset = start + sum(len(b) + len(b) % 2 for _, _, b in tags.values() if len(b) > 4)
    tag(273, 4, [offset + i*block*row_bytes for i in range(len(sizes))])
    header = (b'MM' if big else b'II') + encode('HIH', 42, 8, len(tags))
    extra = b''
    for key, (kind, count, data) in sorted(tags.items()):
        header += encode('HHI', key, kind, count)
        if len(data) > 4:
            header += encode('I', start + len(extra))
            extra += data + b'\0'*(len(data) % 2)
        else:
            header += data.ljust(4, b'\0')
    with path.open('wb') as file:
        file.write(header + b'\0'*4 + extra)
        for y in range(height):
            values = [(x*3821 + y*419 + x*y*31) & maximum for x in range(width)]
            if bits == 16:
                file.write(encode('H'*width, *values))
            else:
                word = 0
                for v in values:
                    word = (word << bits) | v
                file.write((word << (row_bytes*8 - width*bits)).to_bytes(row_bytes, 'big'))


if __name__ == '__main__':
    out = Path(sys.argv[1]).resolve()
    if Path('/Volumes') in (out, *out.parents):
        raise SystemExit('Choose a local temporary directory.')
    out.mkdir(parents=True, exist_ok=True)
    make(out/'Banyan-12.dng', 12, 259)
    make(out/'Banyan-12-curve.dng', 12, 258, nonlinear=True)
    make(out/'Banyan-14-le.dng', 14, 261)
    make(out/'Banyan-14-be.dng', 14, 262, big=True)
    make(out/'Banyan-14-strips.dng', 14, 263, multi=True)
    make(out/'Banyan-16-be.dng', 16, 258, big=True)
    make(out/'Banyan-16-le.dng', 16, 260)
    make(out/'Banyan-fallback.dng', 10, 260)
