import re
rom = open('Shinobi III.bin', 'rb').read()
for tgt in [0x4100, 0x426A, 0x42E0, 0x429A, 0x42BA, 0x40DE, 0x3F8A]:
    pat = bytes([0x4E, 0xB9]) + tgt.to_bytes(4, 'big')
    hits = [m.start() for m in re.finditer(re.escape(pat), rom)]
    print('JSR %06X' % tgt, [hex(h) for h in hits])
    # also JSR (d16,PC)
    for m in re.finditer(b'\x4e\xba', rom):
        off = m.start()
        disp = int.from_bytes(rom[off+2:off+4], 'big', signed=True)
        if off + 2 + disp == tgt:
            print('   JSR(PC) at', hex(off))
