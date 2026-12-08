import re
rom = open('Shinobi III.bin', 'rb').read()
for target in [0x3FE2, 0x3F00]:
    pat = bytes([0x4E, 0xB9]) + target.to_bytes(4, 'big')
    hits = [m.start() for m in re.finditer(re.escape(pat), rom)]
    print('JSR %06X' % target, [hex(h) for h in hits])
    pat2 = bytes([0x4E, 0xBA]) + (0).to_bytes(2, 'big')  # placeholder
# find JSR (d16,PC) targeting 3FE2? scan all 4EBA
for m in re.finditer(b'\x4e\xba', rom):
    off = m.start()
    disp = int.from_bytes(rom[off+2:off+4], 'big', signed=True)
    tgt = off + 2 + disp
    if tgt == 0x3FE2:
        print('JSR(PC) -> 3FE2 at', hex(off))
