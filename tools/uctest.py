from unicorn import *
from unicorn.m68k_const import *

def run(code, regs=None, sr=0x2700):
    uc = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
    uc.mem_map(0, 0x10000)
    uc.mem_write(0x100, code)
    uc.reg_write(UC_M68K_REG_SR, sr)
    if regs:
        for r, v in regs.items():
            uc.reg_write(r, v)
    uc.reg_write(UC_M68K_REG_PC, 0x100)
    try:
        uc.emu_start(0x100, 0x100 + len(code), count=100)
    except UcError as e:
        print('  error:', e)
    return uc

tests = {
    'LSR.W #1,D5': bytes.fromhex('E24D'),
    'ROXL.W #1,D3': bytes.fromhex('E353'),
    'LSL.W #5,D2': bytes.fromhex('EB4A'),
    'MOVE.W SR,D6': bytes.fromhex('40C6'),
    'MOVE.W D6,CCR': bytes.fromhex('44C6'),
    'DBF D4,+12': bytes.fromhex('51CC000C'),
    'MOVEQ #15,D4': bytes.fromhex('780F'),
}
for name, code in tests.items():
    print(name)
    uc = run(code)
    print('  pc=%06X d2=%08X d3=%08X d4=%08X d5=%08X d6=%08X sr=%04X' % (
        uc.reg_read(UC_M68K_REG_PC), uc.reg_read(UC_M68K_REG_D2), uc.reg_read(UC_M68K_REG_D3),
        uc.reg_read(UC_M68K_REG_D4), uc.reg_read(UC_M68K_REG_D5), uc.reg_read(UC_M68K_REG_D6),
        uc.reg_read(UC_M68K_REG_SR)))
