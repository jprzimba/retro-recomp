import sys

vram = open('build/m2658_vram.bin', 'rb').read()
ram = open('build/m2658_ram.bin', 'rb').read()
rom = open('Shinobi III.bin', 'rb').read()

def cells(base, w, h, rows=40):
    out = []
    for r in range(h):
        row = []
        for c in range(min(w, 64)):
            o = base + (r * w + c) * 2
            row.append((vram[o] << 8) | vram[o + 1])
        out.append(row)
    return out

print('plane A row0-3 tile indices (base C000, 64 wide):')
A = cells(0xC000, 64, 64)
for r in range(4):
    print(' r%d' % r, ' '.join('%03X' % (c & 0x7FF) for c in A[r][:24]))
print('plane B row0-3 tile indices (base E000, 64 wide):')
B = cells(0xE000, 64, 64)
for r in range(4):
    print(' r%d' % r, ' '.join('%03X' % (c & 0x7FF) for c in B[r][:24]))

# Search work RAM for a run of plane A cells (first 64 bytes of row 10).
needle = bytes(vram[0xC000 + (10 * 64) * 2: 0xC000 + (10 * 64) * 2 + 64])
print('needle (A row10 first 64 bytes):', needle.hex(' '))
print('in RAM at', ram.find(needle))
print('in ROM at', rom.find(needle))
needle_b = bytes(vram[0xE000 + (10 * 64) * 2: 0xE000 + (10 * 64) * 2 + 64])
print('B needle:', needle_b.hex(' '))
print('B in RAM at', ram.find(needle_b), 'in ROM at', rom.find(needle_b))

# SAT
sat = 0xBC00
print('SAT first 8 entries:')
for i in range(8):
    o = sat + i * 8
    print('  ', '%04X %04X %04X %04X' % ((vram[o]<<8)|vram[o+1], (vram[o+2]<<8)|vram[o+3],
                                          (vram[o+4]<<8)|vram[o+5], (vram[o+6]<<8)|vram[o+7]))
print('VSRAM:')
