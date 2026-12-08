#!/usr/bin/env python3
# Reference execution of the LZSS routine at $003FE2 using Unicorn's M68K core.
import sys
from unicorn import *
from unicorn.m68k_const import *

ROM = open('Shinobi III.bin', 'rb').read()

def u32(x): return x & 0xFFFFFFFF

uc = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
uc.mem_map(0x000000, 0x800000)          # ROM image window
uc.mem_map(0xFF0000, 0x010000)          # work RAM
uc.mem_write(0x000000, ROM)

src = 0x7452
dst = 0xFF9C10
uc.reg_write(UC_M68K_REG_SR, 0x2300)
uc.reg_write(UC_M68K_REG_A0, src)
uc.reg_write(UC_M68K_REG_A1, dst)
uc.reg_write(UC_M68K_REG_A7, 0x00FFFFF4)
uc.reg_write(UC_M68K_REG_PC, 0x003FE2)

stop = [False]
last = []
def hook(uc, address, size, user):
    last.append(address)
    if len(last) > 12:
        last.pop(0)
    if address in (0x4080, 0x407E):
        stop[0] = True
        uc.emu_stop()

def intr(uc, intno, user):
    print('interrupt/exception', intno, 'last pcs:', ['%06X' % p for p in last])
    uc.emu_stop()

uc.hook_add(UC_HOOK_CODE, hook)
uc.hook_add(UC_HOOK_INTR, intr)
try:
    uc.emu_start(0x003FE2, 0, count=5_000_000)
except UcError as e:
    print('uc error', e)

data = uc.mem_read(dst, 2048)
open('build/decomp_unicorn.bin', 'wb').write(bytes(data))
print('unicorn first64:', bytes(data[:64]).hex(' '))
print('pc=%08X a0=%08X a1=%08X' % (
    uc.reg_read(UC_M68K_REG_PC), uc.reg_read(UC_M68K_REG_A0), uc.reg_read(UC_M68K_REG_A1)))

emu = open('build/decomp_emu_6e.bin', 'rb').read()
diff = [i for i in range(min(len(emu), len(data))) if emu[i] != data[i]]
print('emu vs unicorn: diff count', len(diff), 'first', diff[:8])
