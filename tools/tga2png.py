import sys, struct
import zlib

def read_tga(path):
    b = open(path, 'rb').read()
    idlen = b[0]
    typ = b[2]
    w = b[12] | (b[13] << 8)
    h = b[14] | (b[15] << 8)
    bpp = b[16]
    desc = b[17]
    off = 18 + idlen
    px = []
    if typ == 10:
        n = w * h
        while len(px) < n:
            hdr = b[off]; off += 1
            cnt = (hdr & 0x7F) + 1
            if hdr & 0x80:
                p = b[off:off + bpp // 8]; off += bpp // 8
                px.extend([p] * cnt)
            else:
                for _ in range(cnt):
                    p = b[off:off + bpp // 8]; off += bpp // 8
                    px.append(p)
    elif typ == 2:
        for _ in range(w * h):
            p = b[off:off + bpp // 8]; off += bpp // 8
            px.append(p)
    else:
        raise RuntimeError('tga type %d' % typ)
    # TGA rows are bottom-up unless desc bit5 set
    rows = [px[y * w:(y + 1) * w] for y in range(h)]
    if not (desc & 0x20):
        rows.reverse()
    return w, h, rows

def write_png(path, w, h, rows):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for p in rows[y]:
            raw += bytes([p[2], p[1], p[0]])
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xFFFFFFFF)
    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(raw), 9))
    png += chunk(b'IEND', b'')
    open(path, 'wb').write(png)

if __name__ == '__main__':
    src = sys.argv[1]
    dst = sys.argv[2]
    w, h, rows = read_tga(src)
    write_png(dst, w, h, rows)
    print('wrote', dst, w, h)
    # also produce a 320x224 native-scale crop (2x scaled capture)
    if w == 640 and h == 480:
        # game area is 640x448 centered vertically
        top = 16
        out = []
        for y in range(224):
            row = []
            for x in range(320):
                row.append(rows[top + y * 2][x * 2])
            out.append(row)
        write_png(dst.replace('.png', '_native.png'), 320, 224, out)
        print('wrote native 320x224')
