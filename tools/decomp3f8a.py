#!/usr/bin/env python3
# Independent simulator for the planar LZ decompressor at $003F8A.
import sys

ROM = open('Shinobi III.bin', 'rb').read()

def rol16(v, n):
    v &= 0xFFFF
    n &= 15
    return ((v << n) | (v >> (16 - n))) & 0xFFFF

def decomp(a0, cap=0x20000):
    out = bytearray()
    a1 = 0
    d7 = (ROM[a0] << 8) | ROM[a0 + 1]; a0 += 2
    d2 = d7
    d7 &= 0x3FFF
    d2 = (d2 ^ d7) & 0xFFFF
    d2 = rol16(d2, 2)
    d1 = (4 - d2) & 0xFFFF
    if d1 > 15:
        d1 &= 15
    d2 = (1 << d1) & 0xFFFF
    d2 = (d2 - 1) & 0xFFFF
    blocks = d7 + 1
    for _ in range(blocks):
        d5 = ROM[a0]; a0 += 1
        for _ in range(8):
            c = (d5 >> 7) & 1
            d5 = (d5 << 1) & 0xFF
            if c:
                d3 = ROM[a0]; a0 += 1
                d4 = d3 & d2
                off = (d3 >> d1) & 0xFFFF
                dist = ((-off) & 0xFFFF)
                # sign-extend 16-bit
                if dist & 0x8000:
                    dist -= 0x10000
                a2 = a1 + dist - 1
                n = (d4 + 2) & 0xFFFF  # ADDQ.W #1 before DBF => count+2
                for _ in range(n):
                    if 0 <= a2 < len(out):
                        out.append(out[a2])
                    else:
                        out.append(0)
                    a2 += 1
                    a1 += 1
                    if a1 >= cap:
                        return bytes(out), a0
            else:
                out.append(ROM[a0]); a0 += 1
                a1 += 1
                if a1 >= cap:
                    return bytes(out), a0
    return bytes(out), a0

if __name__ == '__main__':
    src = int(sys.argv[1], 16)
    out, end = decomp(src)
    print('src=%06X out=%d end=%06X' % (src, len(out), end))
    print('first64:', out[:64].hex(' '))
    if len(sys.argv) > 2:
        open(sys.argv[2], 'wb').write(out)
        print('wrote', sys.argv[2])
