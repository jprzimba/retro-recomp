import sys, re
from capstone import *

rom = open(sys.argv[1], 'rb').read()
md = Cs(CS_ARCH_M68K, CS_MODE_BIG_ENDIAN | CS_MODE_M68K_000)

ALIAS = {'dbra': 'dbf', 'dbra.w': 'dbf', 'movea': 'move'}
def base(mn):
    mn = mn.lower()
    mn = re.sub(r'\.[bwls]$', '', mn)
    return ALIAS.get(mn, mn)

unknown = []
mn_diff = []
total = 0
with open(sys.argv[2]) as f:
    for line in f:
        parts = line.rstrip('\n').split(' ', 2)
        if len(parts) < 3:
            continue
        addr = int(parts[0], 16)
        otext = parts[2]
        total += 1
        if otext.startswith('('):
            unknown.append((addr, otext))
            continue
        insns = list(md.disasm(rom[addr:addr+16], addr, count=1))
        if not insns:
            continue
        ci = insns[0]
        if base(otext.split(' ')[0]) != base(ci.mnemonic):
            mn_diff.append((addr, otext, ci.mnemonic, ci.op_str))

print(f"total sites: {total}")
print(f"unknown/truncated: {len(unknown)}")
for a, t in unknown[:80]:
    print(f"  {a:06X}: {t}")
print(f"base-mnemonic differences: {len(mn_diff)}")
for a, ot, cm, co in mn_diff[:120]:
    print(f"  {a:06X}: ours {ot!r}   capstone {cm} {co}")
