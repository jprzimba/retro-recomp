import re, sys
rom = open('Shinobi III.bin', 'rb').read()
patterns = [
    (b'\x4e\xb9\x00\xff\x00\x04', 'JSR  FF0004'),
    (b'\x4e\xf9\x00\xff\x00\x04', 'JMP  FF0004'),
    (b'\x4e\xb9\x00\xff\x00\x00', 'JSR  FF0000'),
    (b'\x4e\xf9\x00\xff\x00\x00', 'JMP  FF0000'),
    (b'\x00\xff\x00\x04', 'abs FF0004'),
]
for pat, name in patterns:
    hits = [m.start() for m in re.finditer(re.escape(pat), rom)]
    print(name, [hex(h) for h in hits][:20], 'count', len(hits))
