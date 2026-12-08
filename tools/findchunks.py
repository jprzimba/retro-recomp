vram = open('build/m2658_vram.bin', 'rb').read()
ram = open('build/m2658_ram.bin', 'rb').read()
rom = open('Shinobi III.bin', 'rb').read()

print('VRAM 256-byte chunks found in work RAM / ROM:')
found = []
for off in range(0, 0x10000, 0x100):
    n = vram[off:off+0x100]
    if n.count(0) == len(n):
        continue
    r = ram.find(n)
    m = rom.find(n)
    if r >= 0 or m >= 0:
        found.append((off, r, m))
for off, r, m in found[:80]:
    print('  vram %04X -> ram %s rom %s' % (off, hex(r) if r >= 0 else '-', hex(m) if m >= 0 else '-'))
print('matched chunks:', len(found))
