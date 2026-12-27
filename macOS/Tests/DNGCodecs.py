"""Write deterministic CFA test data. No external decoders or source photos."""
import struct
import sys
import zlib
from pathlib import Path

dest = Path(sys.argv[1])
dest.mkdir(exist_ok=True)
patterns = [(0,1,1,2), (2,1,1,0), (1,0,2,1), (1,2,0,1)]


def pack(bits, one=False):
    bits += ('1' if one else '0') * (-len(bits) % 8)
    return int(bits, 2).to_bytes(len(bits)//8, 'big')


def jpeg(rows, depth, channels, method, length):
    def segment(tag, data):
        return bytes([255, tag]) + struct.pack('>H', len(data)+2) + data
    ids = range(1, channels+1)
    counts = [0]*16
    counts[length-1] = 17
    table = segment(0xc4, bytes([0]+counts+list(range(17))))
    frame = segment(0xc3, struct.pack('>BHHB', depth, len(rows), len(rows[0])//channels, channels)
                    + b''.join(bytes([i,17,0]) for i in ids))
    scan = segment(0xda, bytes([channels])+b''.join(bytes([i,0]) for i in ids)+bytes([method,0,0]))
    codes = []
    for y, row in enumerate(rows):
        for x, value in enumerate(row):
            if x < channels:
                pred = rows[y-1][x] if y else 1 << (depth-1)
            elif not y:
                pred = row[x-channels]
            else:
                a, b, c = row[x-channels], rows[y-1][x], rows[y-1][x-channels]
                pred = [a,b,c,a+b-c,a+(b-c)//2,b+(a-c)//2,(a+b)//2][method-1]
            diff = (value-pred+32768) % 65536 - 32768
            size = abs(diff).bit_length()
            codes.append(f'{size:0{length}b}')
            if 0 < size < 16:
                amplitude = diff if diff > 0 else diff-1+(1 << size)
                codes.append(f'{amplitude:0{size}b}')
    entropy = pack(''.join(codes), True).replace(b'\xff', b'\xff\x00')
    return b'\xff\xd8'+table+frame+scan+entropy+b'\xff\xd9'


def fixture(name, depth=12, w=39, h=34, bh=11, tw=None, method=0, channels=1, length=5,
            pattern=0, bad=None, compression=None, predictor=None, contrast=False):
    compression = compression or (7 if method else 1)
    tags = {}
    def tag(key, typ, value):
        if isinstance(value, int):
            value = [value]
        data = struct.pack('<'+{1:'B',3:'H',4:'I',5:'I',10:'i'}[typ]*len(value), *value)
        tags[key] = typ, len(data)//{1:1,3:2,4:4,5:8,10:8}[typ], data
    def header():
        buf = b'II*\0'+struct.pack('<IH',8,len(tags))
        offset = 14+12*len(tags)
        extra = b''
        for key, (typ,n,data) in sorted(tags.items()):
            buf += struct.pack('<HHI',key,typ,n)
            if len(data)>4:
                buf += struct.pack('<I',offset+len(extra))
                extra += data+b'\0'*(len(data)%2)
            else:
                buf += data.ljust(4,b'\0')
        return buf+b'\0'*4+extra
    mask = (1 << depth)-1
    samples = [[(x*231+y*97+x*y*19) & mask for x in range(w)] for y in range(h)]
    if contrast:
        # Opposite extrema in all directions. At (1,1), predictor 4
        # gives twice the maximum sample, with both residual signs
        # appearing on the row. A 16-bit first sample uses category 16.
        samples = [[mask if (x//channels+y)%2 else 0 for x in range(w)] for y in range(h)]
    if bad == 'residual':
        samples[1][1] = -1
    def little(row):
        return struct.pack('<'+'H'*len(row),*row)
    blocks = []
    bw = tw or w
    for y in range(0,h,bh):
        for x in range(0,w,bw):
            rows = [r[x:x+bw]+[0]*max(0,x+bw-w) for r in samples[y:y+bh]]
            if tw:
                rows += [[0]*bw]*(bh-len(rows))
            if predictor == 2:
                rows = [[r[0]]+[(b-a)&mask for a,b in zip(r,r[1:])] for r in rows]
            if method:
                data = jpeg(rows,depth,channels,method,length)
                if bad == 'huffman':
                    data = data[:7]+b'\x03'+data[8:]
                if bad == 'missing-eoi':
                    data = data[:-2]
                if bad == 'lossy':
                    data = data.replace(b'\xff\xc3', b'\xff\xc0', 1)
            elif depth==16:
                data = b''.join(map(little, rows))
            else:
                data = b''.join(pack(''.join(f'{v:0{depth}b}' for v in r)) for r in rows)
            if compression in (8,32946):
                if bad == 'surplus':
                    data += bytes(1024*1024)
                if bad == 'short':
                    data = data[:-1]
                data = zlib.compress(data)
                if bad == 'checksum':
                    data = data[:-1]+bytes([data[-1]^1])
                if bad == 'trailing':
                    data += zlib.compress(b'x')
                if bad == 'trailer':
                    data = data[:-1]
            blocks.append(data)
    for key,value in [(256,w),(257,h),(50717,mask)]:
        tag(key,4,value)
    for key,value in [(258,depth),(259,compression),(262,32803),(274,6),(277,1),(284,1),
                      (33421,[2,2]),(50711,1),(50713,[2,2]),(50714,[64,65,66,67]),(50778,21)]:
        tag(key,3,value)
    tag(33422,1,patterns[pattern])
    if predictor is not None:
        tag(317,3,predictor)
    tag(50706,1,[1,0 if bad == 'legacy-jpeg' else 4,0,0])
    tag(50721,10,[v for x in [32404,-15371,-4985,-9693,18760,415,556,-2040,10572] for v in (x,10000)])
    tag(50728,5,[1,2,1,1,2,3])
    start, count = (324,325) if tw else (273,279)
    if tw:
        tag(322,4,tw)
    tag(323 if tw else 278,4,bh)
    if bad == 'opcode':
        tag(51008,1,1)
    if bad == 'white':
        tag(50717,4,mask+1)
    if bad == 'compression':
        tag(259,3,8)
    if bad == 'calibration':
        tag(50778,3,17)
    if bad == 'fill-order':
        tag(266,3,2)
    if bad == 'mixed':
        tag(322,4,32)
    if bad == 'phase':
        tag(33422,1,[0,2,1,1])
    tag(count,4,list(map(len,blocks)))
    tag(start,4,[0]*len(blocks))
    # Reverse physical block order. The directory still names logical blocks.
    offsets = []
    pos = len(header())
    for block in reversed(blocks):
        offsets.append(pos)
        pos += len(block)
    if bad == 'overlap':
        offsets[1] = offsets[0]
    tag(start,4,offsets[::-1])
    payload = header()+b''.join(reversed(blocks))
    if bad == 'truncated':
        payload = payload[:-1]
    if bad:
        (dest/f'bad-{bad}.dng').write_bytes(payload)
    else:
        (dest/f'{name}.dng').write_bytes(payload)
        ref = struct.pack('<IIII',w,h,depth,compression)+bytes(patterns[pattern])
        (dest/f'{name}.bin').write_bytes(ref+b''.join(map(little,samples)))


for i, bits in enumerate([10,12,14,16]):
    fixture(f'packed{bits}',bits,pattern=i)
    fixture(f'tiled{bits}',bits,w=1911,h=131,bh=48,tw=128,pattern=i)
    fixture(f'lossless{bits}',bits,w=40,method=1,channels=2,pattern=i)
for p in range(1,8):
    fixture(f'predictor{p}',16,w=44,channels=4,method=p,length=9 if p==7 else 5)
for bits in [10,12,14,16]:
    for p in [4,5,6]:
        fixture(f'contrast{bits}-{p}',bits,method=p,contrast=True)
fixture('',bad='residual',method=4,contrast=True)
fixture('',16,bad='legacy-jpeg',method=4,contrast=True)
fixture('parallel',14,w=1903,h=151,bh=48,tw=128,method=1,channels=2)
fixture('large-strip',12,w=1911,h=137,bh=17)
fixture('single',16,w=40,h=35,bh=35)
for issue in ['opcode','white','compression','calibration','fill-order','mixed','phase','overlap','truncated']:
    fixture('',bad=issue)
for issue in ['missing-eoi','huffman','lossy']:
    fixture('',bad=issue,method=1)

for bits in [10,12,14,16]:
    fixture(f'deflate{bits}',bits,compression=8)
    fixture(f'delta{bits}',bits,w=53,h=57,bh=32,tw=32,compression=8,predictor=2)
fixture('deflate-large',16,w=1919,h=199,bh=199,compression=8,predictor=1)
fixture('deflate-parallel',16,w=1920,h=185,bh=64,tw=512,compression=32946,predictor=2)
for issue in ['short','surplus','checksum','trailing','trailer']:
    fixture('',bad=issue,compression=8)
fixture('',bad='float-predictor',compression=8,predictor=3)
fixture('',bad='packed-predictor',predictor=2)
fixture('',bad='jpeg-predictor',method=1,predictor=2)

# Optional GPU comparisons of the same scene across different encodings.
if len(sys.argv)>2 and sys.argv[2]=='--metal':
    dest = dest/'equal'
    dest.mkdir(exist_ok=True)
    for pattern, depth in enumerate((10,12,14,16)):
        w,h = (5011,61) if depth==14 else (530,499)
        args = dict(depth=depth,w=w,h=h,pattern=pattern)
        fixture(f'eq{depth}-0-raw',**args,bh=29)
        fixture(f'eq{depth}-1-jpeg',**args,method=1,channels=2,tw=128,bh=64)
        fixture(f'eq{depth}-2-deflate',**args,compression=8,predictor=1,bh=h)
        fixture(f'eq{depth}-3-delta',**args,compression=32946,predictor=2,tw=128,bh=64)
