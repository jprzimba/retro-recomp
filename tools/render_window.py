import struct

vram = open('build/g11_vram.bin', 'rb').read()
cram = open('build/g11_cram.bin', 'rb').read()

def pal(i):
    v = (cram[i*2] << 8) | cram[i*2 + 1]
    r = (v & 7) * 255 // 7
    g = ((v >> 3) & 7) * 255 // 7
    b = ((v >> 6) & 7) * 255 // 7
    return (r, g, b)

def cell(base, stride, r, c):
    o = base + (r * stride + c) * 2
    return (vram[o] << 8) | vram[o + 1]

def tile_px(tile, x, y, hf, vf):
    px = 7 - x if hf else x
    py = 7 - y if vf else y
    a = (tile * 32 + py * 4 + (px >> 1)) & 0xFFFF
    b = vram[a]
    return (b & 0x0F) if (px & 1) else (b >> 4)

W, H = 320, 32
img = [[(0, 0, 0)] * W for _ in range(H)]
base = 0xB000
stride = 64
for y in range(H):
    for x in range(W):
        c = cell(base, stride, y >> 3, x >> 3)
        pix = tile_px(c & 0x7FF, x & 7, y & 7, False, False)
        if pix:
            img[y][x] = pal(((c >> 13) & 3) * 16 + pix)

row = (W * 3 + 3) & ~3
size = 54 + row * H
bmp = bytearray(b'BM' + struct.pack('<IHHI', size, 0, 0, 54))
bmp += struct.pack('<IiiHHIIiiII', 40, W, H, 1, 24, 0, row * H, 2835, 2835, 0, 0)
for y in range(H - 1, -1, -1):
    line = bytearray()
    for x in range(W):
        r, g, b = img[y][x]
        line += bytes([b, g, r])
    line += b'\x00' * (row - len(line))
    bmp += line
open('build/winrender.bmp', 'wb').write(bmp)
print('wrote build/winrender.bmp (window plane rows, textbook)')
