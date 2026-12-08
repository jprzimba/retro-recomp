#!/usr/bin/env python3
# Independent MC68000 mini-simulator for the LZSS routine at $003FE2.
# Compares the decompressed bytes with the emulator's RAM output.
import sys

ROM = open('Shinobi III.bin', 'rb').read()

class Sim:
    def __init__(self, src, dst_base, dst_size=0x20000):
        self.d = [0] * 8
        self.a = [0] * 8
        self.a[0] = src
        self.a[1] = dst_base
        self.a[7] = 0xFFFF00
        self.x = self.n = self.z = self.v = self.c = 0
        self.mem = {}
        self.out = bytearray(dst_size)
        self.out_base = dst_base
        self.pc = 0x3FE2
        self.tracew = False

    def r8(self, addr):
        if self.out_base <= addr < self.out_base + len(self.out):
            return self.out[addr - self.out_base]
        if addr in self.mem:
            return self.mem[addr]
        return ROM[addr] if 0 <= addr < len(ROM) else 0

    def w8(self, addr, v):
        v &= 0xFF
        if self.out_base <= addr < self.out_base + len(self.out):
            idx = addr - self.out_base
            self.out[idx] = v
            if self.tracew and idx < 40:
                print('W %d = %02X (pc=%06X)' % (idx, v, self.pc))
        else:
            self.mem[addr] = v

    def r16(self, addr):
        return (self.r8(addr) << 8) | self.r8(addr + 1)

    def w16(self, addr, v):
        v &= 0xFFFF
        self.w8(addr, v >> 8)
        self.w8(addr + 1, v)

    def sr_byte(self):
        return (self.x << 4) | (self.n << 3) | (self.z << 2) | (self.v << 1) | self.c

    def set_ccr(self, v):
        self.x = (v >> 4) & 1
        self.n = (v >> 3) & 1
        self.z = (v >> 2) & 1
        self.v = (v >> 1) & 1
        self.c = v & 1

    def set_nz(self, v, size):
        mask = 0xFF if size == 1 else 0xFFFF
        sign = 0x80 if size == 1 else 0x8000
        v &= mask
        self.n = 1 if v & sign else 0
        self.z = 1 if v == 0 else 0

    def branch(self, op, taken):
        if (op & 0xFF) == 0:
            disp = self.r16(self.pc + 2)
            disp = ((disp ^ 0x8000) - 0x8000)
            self.pc += 4
        else:
            disp = ((op & 0xFF) ^ 0x80) - 0x80
            self.pc += 2
        if taken:
            self.pc += disp

    def run(self, max_steps=20_000_000):
        trace = 0
        for _ in range(max_steps):
            op = self.r16(self.pc)
            if trace < 100000:
                print('E %06X %08X %08X %08X %08X %08X %08X %08X %06X %06X %06X %d%d%d%d%d' %
                      (self.pc, self.d[0], self.d[1], self.d[2], self.d[3], self.d[4], self.d[5], self.d[6],
                       self.a[0], self.a[1], self.a[7],
                       self.x, self.z, self.n, self.v, self.c))
                trace += 1
            if (op & 0xF8F8) == 0x50C8:            # DBF Dn,target
                reg = op & 7
                disp = self.r16(self.pc + 2)
                disp = ((disp ^ 0x8000) - 0x8000)
                target = self.pc + 2 + disp
                v = ((self.d[reg] & 0xFFFF) - 1) & 0xFFFF
                self.d[reg] = (self.d[reg] & 0xFFFF0000) | v
                self.set_nz(v, 2)
                self.pc = target if v != 0xFFFF else self.pc + 4
            elif op == 0x558F: self.a[7] -= 2; self.pc += 2
            elif op == 0x1F58:
                disp = self.r16(self.pc + 2)
                self.w8(self.a[7] + disp, self.r8(self.a[0])); self.a[0] += 1; self.pc += 4
            elif op == 0x1E98: self.w8(self.a[7], self.r8(self.a[0])); self.a[0] += 1; self.pc += 2
            elif op == 0x3A17:
                self.d[5] = (self.d[5] & 0xFFFF0000) | self.r16(self.a[7])
                self.set_nz(self.d[5], 2); self.pc += 2
            elif (op & 0xF100) == 0x7000:
                self.d[(op >> 9) & 7] = ((op & 0xFF) ^ 0x80) - 0x80; self.pc += 2
            elif op == 0xE24D:
                v = self.d[5] & 0xFFFF
                self.c = v & 1; self.x = self.c; v >>= 1
                self.d[5] = (self.d[5] & 0xFFFF0000) | v
                self.set_nz(v, 2); self.v = 0; self.pc += 2
            elif op == 0x40C6:
                self.d[6] = (self.d[6] & 0xFFFF0000) | (0x2700 | self.sr_byte()); self.pc += 2
            elif op == 0x44C6: self.set_ccr(self.d[6] & 0x1F); self.pc += 2
            elif op == 0xE353:
                v = self.d[3] & 0xFFFF
                newx = (v >> 15) & 1; self.c = newx
                v = ((v << 1) | self.x) & 0xFFFF; self.x = newx
                self.d[3] = (self.d[3] & 0xFFFF0000) | v
                self.set_nz(v, 2); self.v = 0; self.pc += 2
            elif op == 0x5243:
                v = ((self.d[3] & 0xFFFF) + 1) & 0xFFFF
                self.d[3] = (self.d[3] & 0xFFFF0000) | v; self.set_nz(v, 2); self.pc += 2
            elif op == 0x1418:
                self.d[2] = (self.d[2] & 0xFFFFFF00) | self.r8(self.a[0]); self.a[0] += 1
                self.set_nz(self.d[2], 1); self.pc += 2
            elif op == 0x1018:
                self.d[0] = (self.d[0] & 0xFFFFFF00) | self.r8(self.a[0]); self.a[0] += 1
                self.set_nz(self.d[0], 1); self.pc += 2
            elif op == 0x1218:
                self.d[1] = (self.d[1] & 0xFFFFFF00) | self.r8(self.a[0]); self.a[0] += 1
                self.set_nz(self.d[1], 1); self.pc += 2
            elif op == 0x1401:
                self.d[2] = (self.d[2] & 0xFFFFFF00) | (self.d[1] & 0xFF)
                self.set_nz(self.d[2], 1); self.pc += 2
            elif op == 0x1400:
                self.d[2] = (self.d[2] & 0xFFFFFF00) | (self.d[0] & 0xFF)
                self.set_nz(self.d[2], 1); self.pc += 2
            elif op == 0xEB4A:
                v = (self.d[2] & 0xFFFF) << 5
                self.c = (v >> 16) & 1; v &= 0xFFFF
                self.d[2] = (self.d[2] & 0xFFFF0000) | v; self.set_nz(v, 2); self.pc += 2
            elif op == 0x0241:
                imm = self.r16(self.pc + 2); v = (self.d[1] & imm) & 0xFFFF
                self.d[1] = (self.d[1] & 0xFFFF0000) | v; self.set_nz(v, 2); self.pc += 4
            elif op == 0x1601:
                self.d[3] = (self.d[3] & 0xFFFFFF00) | (self.d[1] & 0xFF)
                self.set_nz(self.d[3], 1); self.pc += 2
            elif op == 0x1031:
                ext = self.r16(self.pc + 2)
                disp = ((ext & 0xFF) ^ 0x80) - 0x80
                idx = ((self.d[2] & 0xFFFF) ^ 0x8000) - 0x8000
                self.d[0] = (self.d[0] & 0xFFFFFF00) | self.r8((self.a[1] + disp + idx) & 0xFFFFFF)
                self.set_nz(self.d[0], 1); self.pc += 4
            elif op == 0x12C0: self.w8(self.a[1], self.d[0]); self.a[1] += 1; self.pc += 2
            elif op == 0x12D8:
                self.w8(self.a[1], self.r8(self.a[0])); self.a[0] += 1; self.a[1] += 1; self.pc += 2
            elif op == 0x0C01:
                imm = self.r16(self.pc + 2) & 0xFF; a = self.d[1] & 0xFF
                v = (a - imm) & 0xFF; self.c = 1 if a < imm else 0
                self.set_nz(v, 1); self.pc += 4
            elif (op & 0xFF00) == 0x6700: self.branch(op, self.z)
            elif (op & 0xFF00) == 0x6600: self.branch(op, not self.z)
            elif (op & 0xFF00) == 0x6400: self.branch(op, not self.c)
            elif (op & 0xFF00) == 0x6500: self.branch(op, self.c)
            elif (op & 0xFF00) == 0x6000: self.branch(op, True)
            elif op == 0x548F: self.a[7] += 2; self.pc += 2
            elif op == 0x4E75: return bytes(self.out[: self.a[1] - self.out_base])
            else:
                raise RuntimeError('unknown opcode %04X at %06X' % (op, self.pc))
        raise RuntimeError('step limit')

if __name__ == '__main__':
    src = int(sys.argv[1], 16) if len(sys.argv) > 1 else 0x7452
    s = Sim(src, 0x100000)
    # Match the caller state observed in the emulator trace at $003FE2.
    s.d[1] = 0x00001110
    s.d[2] = 0x11100000
    s.d[5] = 0x0000FFFF
    s.d[6] = 0x0000FFFF
    s.a[7] = 0x00FFFFF4
    s.tracew = True
    out = s.run()
    print('src=%06X out=%d bytes' % (src, len(out)))
    print('first64:', out[:64].hex(' '))
    outpath = sys.argv[2] if len(sys.argv) > 2 else 'build/decomp_py.bin'
    open(outpath, 'wb').write(out)
    print('wrote', outpath)
