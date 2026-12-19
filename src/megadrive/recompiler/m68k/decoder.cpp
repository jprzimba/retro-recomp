#include "megadrive/recompiler/m68k/decoder.h"
#include <bit>
#include <cstdio>
#include <cstdarg>

namespace RetroRecomp::m68k {
namespace {

struct Cursor {
    const u8* rom;
    size_t size;
    u32 pos;
    u32 base = 0;
    bool ok = true;

    u16 word() {
        if (pos < base || pos + 2 - base > size) {
            ok = false;
            return 0;
        }
        u16 v = readBE16(rom + (pos - base));
        pos += 2;
        return v;
    }
    u32 longword() {
        if (pos < base || pos + 4 - base > size) {
            ok = false;
            return 0;
        }
        u32 v = readBE32(rom + (pos - base));
        pos += 4;
        return v;
    }
};

u8 sizeFromBits(u16 bits) {
    switch (bits & 3) {
    case 0: return 1;
    case 1: return 2;
    case 2: return 4;
    default: return 0;
    }
}

bool decodeEa(Cursor& c, u8 mode, u8 reg, u8 size, Ea& ea, bool pcAllowed,
              bool destination, std::string& err) {
    ea = {};
    ea.reg = reg;
    switch (mode) {
    case 0:
        ea.kind = EaKind::Dn;
        return true;
    case 1:
        ea.kind = EaKind::An;
        return true;
    case 2:
        ea.kind = EaKind::Indirect;
        ea.altSp = (reg == 7 && size == 1);
        return true;
    case 3:
        ea.kind = EaKind::PostInc;
        ea.altSp = (reg == 7 && size == 1);
        return true;
    case 4:
        ea.kind = EaKind::PreDec;
        ea.altSp = (reg == 7 && size == 1);
        return true;
    case 5: {
        u16 d = c.word();
        if (!c.ok) {
            err = "truncated displacement extension";
            return false;
        }
        ea.kind = EaKind::Disp;
        ea.disp = static_cast<s16>(d);
        ea.altSp = (reg == 7 && size == 1);
        return true;
    }
    case 6: {
        u16 ext = c.word();
        if (!c.ok) {
            err = "truncated index extension";
            return false;
        }
        ea.kind = EaKind::Index;
        ea.disp = static_cast<s8>(ext & 0xFF);
        ea.indexIsAn = (ext & 0x8000) != 0;
        ea.indexReg = static_cast<u8>((ext >> 12) & 7);
        ea.indexIsLong = (ext & 0x0800) != 0;
        // The 68000 has no index scale field (bits 10-9 are reserved);
        // scaling is a 68020 invention. X-Men 2's fixed-point library
        // uses JMP -2(PC,A1) with extension $92FE (reserved bit 9 set):
        // hardware ignores it, but applying scale=2 landed at $15C230
        // instead of $15C22E and vector-4-looped the boot.
        ea.scale = 1;
        ea.altSp = (reg == 7 && size == 1);
        return true;
    }
    case 7:
        switch (reg) {
        case 0: {
            u16 w = c.word();
            if (!c.ok) {
                err = "truncated absolute word";
                return false;
            }
            ea.kind = EaKind::AbsW;
            ea.value = signExtend16(w);
            return true;
        }
        case 1: {
            ea.kind = EaKind::AbsL;
            ea.value = c.longword();
            if (!c.ok) {
                err = "truncated absolute long";
                return false;
            }
            return true;
        }
        case 2: {
            // In destination position mode 7/reg 2 is (xxx).W; as a source it
            // is PC-relative when PC-relative addressing is permitted.
            u16 w = c.word();
            if (!c.ok) {
                err = "truncated absolute/PC displacement";
                return false;
            }
            if (destination) {
                ea.kind = EaKind::AbsW;
                ea.value = signExtend16(w);
                return true;
            }
            if (!pcAllowed) {
                err = "PC-relative EA is not valid here";
                return false;
            }
            ea.kind = EaKind::PcDisp;
            u32 base = c.pos - 2; // extension word address
            ea.value = base + static_cast<s16>(w);
            ea.disp = static_cast<s16>(w);
            return true;
        }
        case 3: {
            if (destination) {
                ea.kind = EaKind::AbsL;
                ea.value = c.longword();
                if (!c.ok) {
                    err = "truncated absolute long";
                    return false;
                }
                return true;
            }
            if (!pcAllowed) {
                err = "PC-relative indexed EA is not valid here";
                return false;
            }
            u16 ext = c.word();
            if (!c.ok) {
                err = "truncated PC index";
                return false;
            }
            ea.kind = EaKind::PcIndex;
            ea.disp = static_cast<s8>(ext & 0xFF);
            ea.indexIsAn = (ext & 0x8000) != 0;
            ea.indexReg = static_cast<u8>((ext >> 12) & 7);
            ea.indexIsLong = (ext & 0x0800) != 0;
            ea.scale = 1; // no scale field on the 68000 (see mode 6 above)
            u32 base = c.pos - 2;
            ea.value = base + static_cast<s8>(ext & 0xFF);
            return true;
        }
        case 4: {
            if (destination) {
                err = "immediate destination is invalid";
                return false;
            }
            ea.kind = EaKind::Imm;
            switch (size) {
            case 1: {
                u16 w = c.word();
                if (!c.ok) {
                    err = "truncated byte immediate";
                    return false;
                }
                ea.value = w & 0xFF;
                break;
            }
            case 2: {
                u16 w = c.word();
                if (!c.ok) {
                    err = "truncated word immediate";
                    return false;
                }
                ea.value = w;
                break;
            }
            case 4:
                ea.value = c.longword();
                if (!c.ok) {
                    err = "truncated long immediate";
                    return false;
                }
                break;
            default: err = "immediate with unsized operand"; return false;
            }
            return true;
        }
        default:
            err = "reserved EA mode 7 register";
            return false;
        }
    }
    err = "invalid EA mode";
    return false;
}

Mnemonic shiftMnemonic(u16 type, bool left) {
    switch (type & 3) {
    case 0: return left ? Mnemonic::Asl : Mnemonic::Asr;
    case 1: return left ? Mnemonic::Lsl : Mnemonic::Lsr;
    case 2: return left ? Mnemonic::Roxl : Mnemonic::Roxr;
    default: return left ? Mnemonic::Rol : Mnemonic::Ror;
    }
}

DecodeOutcome fail(DecodeStatus s, const char* msg, const Insn& insn) {
    DecodeOutcome o;
    o.status = s;
    o.message = msg;
    o.insn = insn;
    return o;
}

DecodeOutcome finish(Cursor& c, Insn& insn, DecodeStatus status = DecodeStatus::Ok) {
    insn.length = static_cast<u8>(c.pos - insn.address);
    insn.cycles = estimateCycles(insn);
    DecodeOutcome o;
    o.status = status;
    o.insn = insn;
    return o;
}

} // namespace

DecodeOutcome decode(const u8* rom, size_t size, u32 addr, u32 memBase) {
    if (addr < memBase || addr + 2 - memBase > size)
        return fail(DecodeStatus::Truncated, "address outside image", {});
    u16 op = readBE16(rom + (addr - memBase));
    return decodeWord(rom, size, addr, op, memBase);
}

DecodeOutcome decodeWord(const u8* rom, size_t size, u32 addr, u16 op, u32 memBase) {
    Cursor c{ rom, size, addr, memBase, true };
    c.word(); // consume opcode
    Insn in;
    in.address = addr;
    in.opcode = op;
    std::string err;

    auto readImm = [&](u8 sz) -> bool {
        switch (sz) {
        case 1: {
            u16 w = c.word();
            if (!c.ok) {
                err = "truncated byte immediate";
                return false;
            }
            in.immediate = w & 0xFF;
            return true;
        }
        case 2: {
            u16 w = c.word();
            if (!c.ok) {
                err = "truncated word immediate";
                return false;
            }
            in.immediate = w;
            return true;
        }
        case 4:
            in.immediate = c.longword();
            if (!c.ok) {
                err = "truncated long immediate";
                return false;
            }
            return true;
        default: err = "invalid immediate size"; return false;
        }
    };

    const u8 line = static_cast<u8>(op >> 12);

    // -----------------------------------------------------------------
    // Exact system instructions and line 4 (miscellaneous) handling first.
    // -----------------------------------------------------------------
    switch (op) {
    case 0x4E71: in.mnemonic = Mnemonic::Nop; return finish(c, in);
    case 0x4E72:
        in.mnemonic = Mnemonic::Stop;
        in.size = 2;
        in.sized = true;
        {
            u16 w = c.word();
            if (!c.ok) return fail(DecodeStatus::Truncated, "truncated STOP", in);
            in.immediate = w;
        }
        return finish(c, in);
    case 0x4E73: in.mnemonic = Mnemonic::Rte; return finish(c, in);
    case 0x4E75: in.mnemonic = Mnemonic::Rts; return finish(c, in);
    case 0x4E76: in.mnemonic = Mnemonic::TrapV; return finish(c, in);
    case 0x4E77: in.mnemonic = Mnemonic::Rtr; return finish(c, in);
    case 0x4E70: in.mnemonic = Mnemonic::Reset; return finish(c, in);
    case 0x4AFC: in.mnemonic = Mnemonic::Illegal; return finish(c, in);
    default: break;
    }

    if (line == 4) {
        if ((op & 0xFFF0) == 0x4E40) {
            in.mnemonic = Mnemonic::Trap;
            in.vector = static_cast<u8>(op & 0xF);
            return finish(c, in);
        }
        if ((op & 0xFFF8) == 0x4E50) {
            in.mnemonic = Mnemonic::Link;
            in.reg = static_cast<u8>(op & 7);
            in.a.kind = EaKind::An;
            in.a.reg = in.reg;
            in.immediate = c.word();
            if (!c.ok) return fail(DecodeStatus::Truncated, "truncated LINK", in);
            in.size = 2;
            in.sized = true;
            return finish(c, in);
        }
        if ((op & 0xFFF8) == 0x4E58) {
            in.mnemonic = Mnemonic::Unlk;
            in.reg = static_cast<u8>(op & 7);
            in.a.kind = EaKind::An;
            in.a.reg = in.reg;
            return finish(c, in);
        }
        if ((op & 0xFFF8) == 0x4E60 || (op & 0xFFF8) == 0x4E68) {
            in.mnemonic = Mnemonic::MoveUSP;
            in.reg = static_cast<u8>(op & 7);
            in.a.kind = EaKind::An;
            in.a.reg = in.reg;
            in.toMemory = (op & 0xFFF8) == 0x4E60;
            return finish(c, in);
        }
        if ((op & 0xFFC0) == 0x4E80) {
            in.mnemonic = Mnemonic::Jsr;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 4, in.a, true, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if ((op & 0xFFC0) == 0x4EC0) {
            in.mnemonic = Mnemonic::Jmp;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 4, in.a, true, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if ((op & 0xFFC0) == 0x40C0) {
            in.mnemonic = Mnemonic::MoveFromSR;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 2, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            in.size = 2;
            in.sized = true;
            return finish(c, in);
        }
        if ((op & 0xFFC0) == 0x46C0) {
            in.mnemonic = Mnemonic::MoveToSR;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 2, in.a, false, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            in.size = 2;
            in.sized = true;
            return finish(c, in);
        }
        if ((op & 0xFFC0) == 0x42C0 || (op & 0xFFC0) == 0x44C0) {
            // MOVE from/to CCR. These encodings are used by the target ROM and
            // are implemented by the CPU core; some references classify them
            // as 68010 additions, so this is documented in COMPATIBILITY.md.
            in.mnemonic = (op & 0xFFC0) == 0x42C0 ? Mnemonic::MoveFromCCR : Mnemonic::MoveToCCR;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 2, in.a,
                          (op & 0xFFC0) == 0x44C0, (op & 0xFFC0) == 0x42C0, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            in.size = 2;
            in.sized = true;
            return finish(c, in);
        }
        // TAS must be tested before the CLR/NEG/NOT/TST catch-all
        // below: its encoding (0100 1010 11xx xxxx) also matches that
        // group's 0x4A00 mask, where bits 7-6 are a size field instead
        // of part of the opcode. With the catch-all first, every TAS
        // failed with "invalid size for unary instruction" (Caesar's
        // Palace spins in a permanent black reboot loop: its init
        // calls TAS.B (A0) unconditionally and every exception vector
        // restarts the game).
        if ((op & 0xFFC0) == 0x4AC0) {
            in.mnemonic = Mnemonic::Tas;
            in.size = 1;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 1, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if ((op & 0xFF00) == 0x4200 || (op & 0xFF00) == 0x4400 ||
            (op & 0xFF00) == 0x4600 || (op & 0xFF00) == 0x4A00) {
            Mnemonic m = Mnemonic::Tst;
            if ((op & 0xFF00) == 0x4200)
                m = Mnemonic::Clr;
            else if ((op & 0xFF00) == 0x4400)
                m = Mnemonic::Neg;
            else if ((op & 0xFF00) == 0x4600)
                m = Mnemonic::Not;
            u8 sz = sizeFromBits((op >> 6) & 3);
            if (!sz) return fail(DecodeStatus::Unknown, "invalid size for unary instruction", in);
            in.mnemonic = m;
            in.size = sz;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, sz, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if ((op & 0xFFC0) == 0x4800) {
            in.mnemonic = Mnemonic::Nbcd;
            in.size = 1;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 1, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if ((op & 0xFF00) == 0x4000) {
            u8 sz = sizeFromBits((op >> 6) & 3);
            if (!sz) return fail(DecodeStatus::Unknown, "invalid NEGX size", in);
            in.mnemonic = Mnemonic::NegX;
            in.size = sz;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, sz, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if ((op & 0xF1C0) == 0x4180) {
            in.mnemonic = Mnemonic::Chk;
            in.size = 2;
            in.sized = true;
            in.b.kind = EaKind::Dn;
            in.b.reg = static_cast<u8>((op >> 9) & 7);
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 2, in.a, true, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if ((op & 0xF1C0) == 0x41C0) {
            in.mnemonic = Mnemonic::Lea;
            in.size = 4;
            in.sized = true;
            in.b.kind = EaKind::An;
            in.b.reg = static_cast<u8>((op >> 9) & 7);
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 4, in.a, true, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            if (in.a.kind == EaKind::Dn || in.a.kind == EaKind::An ||
                in.a.kind == EaKind::PostInc || in.a.kind == EaKind::PreDec ||
                in.a.kind == EaKind::Imm)
                return fail(DecodeStatus::Unknown, "invalid LEA source", in);
            return finish(c, in);
        }
        if ((op & 0xF1C0) == 0x4100) {
            in.mnemonic = Mnemonic::Chk;
            return finish(c, in, DecodeStatus::Unsupported); // CHK.L is 68020+
        }
        if ((op & 0xFFF8) == 0x4840) {
            in.mnemonic = Mnemonic::Swap;
            in.size = 4;
            in.sized = true;
            in.a.kind = EaKind::Dn;
            in.a.reg = static_cast<u8>(op & 7);
            return finish(c, in);
        }
        if ((op & 0xFFC0) == 0x4840) {
            in.mnemonic = Mnemonic::Pea;
            in.size = 4;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 4, in.a, true, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            if (in.a.kind == EaKind::Dn || in.a.kind == EaKind::An ||
                in.a.kind == EaKind::PostInc || in.a.kind == EaKind::PreDec ||
                in.a.kind == EaKind::Imm)
                return fail(DecodeStatus::Unknown, "invalid PEA source", in);
            return finish(c, in);
        }
        if ((op & 0xFFF8) == 0x4880) {
            in.mnemonic = Mnemonic::Ext;
            in.size = 2;
            in.sized = true;
            in.a.kind = EaKind::Dn;
            in.a.reg = static_cast<u8>(op & 7);
            return finish(c, in);
        }
        if ((op & 0xFFF8) == 0x48C0) {
            in.mnemonic = Mnemonic::Ext;
            in.size = 4;
            in.sized = true;
            in.a.kind = EaKind::Dn;
            in.a.reg = static_cast<u8>(op & 7);
            return finish(c, in);
        }
        // MOVEM: 0x4880/0x48C0 register -> memory, 0x4C80/0x4CC0 memory -> register.
        if ((op & 0xFB80) == 0x4880) {
            u8 mode = (op >> 3) & 7;
            if (mode != 0) {
                bool toMem = (op & 0x0400) == 0;
                u8 sz = (op & 0x0040) ? 4 : 2;
                in.mnemonic = Mnemonic::MoveM;
                in.size = sz;
                in.sized = true;
                in.toMemory = toMem;
                // The register-list mask is the first extension word. Only the
                // effective address (modes 5/6/7) adds further extension words
                // after it, so the mask must be read before decodeEa().
                in.regMask = c.word();
                if (!c.ok) return fail(DecodeStatus::Truncated, "truncated MOVEM mask", in);
                if (!decodeEa(c, mode, op & 7, sz, in.a, true, toMem, err))
                    return fail(DecodeStatus::Unknown, err.c_str(), in);
                return finish(c, in);
            }
        }
        return fail(DecodeStatus::Unknown, "unhandled line 4 opcode", in);
    }

    if (line == 0) {
        // MOVEP (bit 8 set, EA mode An direct).
        if ((op & 0x0100) && (((op >> 3) & 7) == 1) && ((op & 0xF000) == 0)) {
            in.mnemonic = Mnemonic::MoveP;
            in.reg = static_cast<u8>((op >> 9) & 7);
            in.toMemory = (op & 0x0080) != 0;
            in.size = (op & 0x0040) ? 4 : 2;
            in.sized = true;
            in.a.kind = EaKind::Dn;
            in.a.reg = in.reg;
            in.b.kind = EaKind::Disp;
            in.b.reg = static_cast<u8>(op & 7);
            u16 d = c.word();
            if (!c.ok) return fail(DecodeStatus::Truncated, "truncated MOVEP displacement", in);
            in.b.disp = static_cast<s16>(d);
            return finish(c, in);
        }
        // Static BTST/BCHG/BCLR/BSET with immediate bit number.
        if ((op & 0xFF00) == 0x0800) {
            u16 bitsel = c.word();
            if (!c.ok) return fail(DecodeStatus::Truncated, "truncated bit number", in);
            in.immediate = bitsel & 0xFF;
            switch ((op >> 6) & 3) {
            case 0: in.mnemonic = Mnemonic::Btst; break;
            case 1: in.mnemonic = Mnemonic::Bchg; break;
            case 2: in.mnemonic = Mnemonic::Bclr; break;
            default: in.mnemonic = Mnemonic::Bset; break;
            }
            // Bit operations on a data register operate on 32 bits; memory
            // bit operations operate on a byte on the 68000.
            in.size = (((op >> 3) & 7) == 0) ? 4 : 1;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, in.size, in.a, true, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        // Dynamic bit operations: Dn supplies the bit number
        // (0000 rrr1 oo mmm rrr). Matching only 0x01xx would reject every
        // form where the bit index is not D0.
        if ((op & 0xF100) == 0x0100) {
            in.reg = static_cast<u8>((op >> 9) & 7);
            switch ((op >> 6) & 3) {
            case 0: in.mnemonic = Mnemonic::Btst; break;
            case 1: in.mnemonic = Mnemonic::Bchg; break;
            case 2: in.mnemonic = Mnemonic::Bclr; break;
            default: in.mnemonic = Mnemonic::Bset; break;
            }
            in.size = (((op >> 3) & 7) == 0) ? 4 : 1;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, in.size, in.a, true, false, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        // Immediate arithmetic / logical.
        u16 group = op & 0xFF00;
        Mnemonic m = Mnemonic::Illegal;
        bool ccrForm = false, srForm = false;
        if (group == 0x0000 || group == 0x0200 || group == 0x0400 ||
            group == 0x0600 || group == 0x0A00 || group == 0x0C00) {
            if (op == 0x003C) {
                m = Mnemonic::OrIToCCR;
                ccrForm = true;
            } else if (op == 0x007C) {
                m = Mnemonic::OrIToSR;
                srForm = true;
            } else if (op == 0x023C) {
                m = Mnemonic::AndIToCCR;
                ccrForm = true;
            } else if (op == 0x027C) {
                m = Mnemonic::AndIToSR;
                srForm = true;
            } else if (op == 0x0A3C) {
                m = Mnemonic::EorIToCCR;
                ccrForm = true;
            } else if (op == 0x0A7C) {
                m = Mnemonic::EorIToSR;
                srForm = true;
            } else {
                switch (group) {
                case 0x0000: m = Mnemonic::OrI; break;
                case 0x0200: m = Mnemonic::AndI; break;
                case 0x0400: m = Mnemonic::SubI; break;
                case 0x0600: m = Mnemonic::AddI; break;
                case 0x0A00: m = Mnemonic::EorI; break;
                default: m = Mnemonic::CmpI; break;
                }
            }
            u8 sz = sizeFromBits((op >> 6) & 3);
            if (!ccrForm && !srForm && !sz)
                return fail(DecodeStatus::Unknown, "invalid immediate instruction size", in);
            in.mnemonic = m;
            in.size = ccrForm ? 1 : (srForm ? 2 : sz);
            in.sized = true;
            if (!readImm(in.size)) return fail(DecodeStatus::Truncated, err.c_str(), in);
            if (ccrForm || srForm) return finish(c, in);
            if (!decodeEa(c, (op >> 3) & 7, op & 7, sz, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        return fail(DecodeStatus::Unknown, "unhandled line 0 opcode", in);
    }

    if (line >= 1 && line <= 3) {
        u8 sz = line == 1 ? 1 : (line == 2 ? 4 : 2);
        u8 srcMode = (op >> 3) & 7, srcReg = op & 7;
        u8 dstMode = (op >> 6) & 7, dstReg = (op >> 9) & 7;
        if (!decodeEa(c, srcMode, srcReg, sz, in.a, true, false, err))
            return fail(DecodeStatus::Unknown, err.c_str(), in);
        if (!decodeEa(c, dstMode, dstReg, sz, in.b, false, true, err))
            return fail(DecodeStatus::Unknown, err.c_str(), in);
        in.size = sz;
        in.sized = true;
        if (dstMode == 1) {
            if (sz == 1) return fail(DecodeStatus::Unknown, "MOVEA.B does not exist", in);
            in.mnemonic = Mnemonic::MoveA;
        } else {
            in.mnemonic = Mnemonic::Move;
        }
        return finish(c, in);
    }

    if (line == 5) {
        if ((op & 0xF0F8) == 0x50C8) {
            in.mnemonic = Mnemonic::DBcc;
            in.cond = static_cast<Condition>((op >> 8) & 0xF);
            in.b.kind = EaKind::Dn;
            in.b.reg = static_cast<u8>(op & 7);
            u16 d = c.word();
            if (!c.ok) return fail(DecodeStatus::Truncated, "truncated DBcc displacement", in);
            in.branchDisp = static_cast<s16>(d);
            in.target = addr + 2 + in.branchDisp;
            return finish(c, in);
        }
        if ((op & 0x00C0) == 0x00C0) {
            in.mnemonic = Mnemonic::Scc;
            in.cond = static_cast<Condition>((op >> 8) & 0xF);
            in.size = 1;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 1, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        u8 sz = sizeFromBits((op >> 6) & 3);
        if (!sz) return fail(DecodeStatus::Unknown, "invalid ADDQ/SUBQ size", in);
        in.mnemonic = (op & 0x0100) ? Mnemonic::SubQ : Mnemonic::AddQ;
        in.immediate = (op >> 9) & 7;
        if (in.immediate == 0) in.immediate = 8;
        in.size = sz;
        in.sized = true;
        if (!decodeEa(c, (op >> 3) & 7, op & 7, sz, in.a, false, true, err))
            return fail(DecodeStatus::Unknown, err.c_str(), in);
        return finish(c, in);
    }

    if (line == 6) {
        in.cond = static_cast<Condition>((op >> 8) & 0xF);
        if (in.cond == Condition::T)
            in.mnemonic = Mnemonic::Bra;
        else if (in.cond == Condition::F)
            in.mnemonic = Mnemonic::Bsr;
        else
            in.mnemonic = Mnemonic::Bcc;
        s8 d8 = static_cast<s8>(op & 0xFF);
        if ((op & 0xFF) == 0) {
            u16 d16 = c.word();
            if (!c.ok) return fail(DecodeStatus::Truncated, "truncated branch displacement", in);
            in.branchDisp = static_cast<s16>(d16);
            in.size = 2;
        } else {
            in.branchDisp = static_cast<u32>(static_cast<s32>(d8));
            in.size = 1;
        }
        in.sized = true;
        in.target = addr + 2 + in.branchDisp;
        // A byte displacement of 0xFF is a legal -1 on the 68000. The 68020
        // 32-bit branch extension is intentionally not accepted.
        return finish(c, in);
    }

    if (line == 7) {
        if (op & 0x0100) return fail(DecodeStatus::Unknown, "illegal MOVEQ encoding", in);
        in.mnemonic = Mnemonic::MoveQ;
        in.size = 4;
        in.sized = true;
        in.b.kind = EaKind::Dn;
        in.b.reg = static_cast<u8>((op >> 9) & 7);
        in.immediate = signExtend8(op & 0xFF);
        return finish(c, in);
    }

    // Lines 8, 9, B, C, D share an opmode encoding.
    if (line == 8 || line == 9 || line == 0xB || line == 0xC || line == 0xD) {
        u8 opmode = (op >> 6) & 7;
        u8 sz = (opmode == 0) ? 1 : (opmode == 1 ? 2 : (opmode == 2 ? 4 : 0));
        u8 dn = static_cast<u8>((op >> 9) & 7);
        u8 eaMode = (op >> 3) & 7, eaReg = op & 7;

        auto decodeSrc = [&](u8 s, bool pcOk, bool dest) {
            return decodeEa(c, eaMode, eaReg, s, in.a, pcOk, dest, err);
        };

        if (line == 8) {
            if (opmode <= 2) {
                in.mnemonic = Mnemonic::Or;
                in.size = sz;
                in.sized = true;
                if (!decodeSrc(sz, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            if (opmode == 3) {
                in.mnemonic = Mnemonic::DivU;
                in.size = 2;
                in.sized = true;
                if (!decodeSrc(2, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            if ((op & 0xF1F0) == 0x8100) {
                in.mnemonic = Mnemonic::Sbcd;
                in.size = 1;
                in.sized = true;
                in.reg = static_cast<u8>(op & 7);
                if (op & 0x0008) {
                    in.a.kind = EaKind::PreDec;
                    in.a.reg = static_cast<u8>(op & 7);
                    in.b.kind = EaKind::PreDec;
                    in.b.reg = dn;
                } else {
                    in.a.kind = EaKind::Dn;
                    in.a.reg = static_cast<u8>(op & 7);
                    in.b.kind = EaKind::Dn;
                    in.b.reg = dn;
                }
                return finish(c, in);
            }
            if (opmode >= 4 && opmode <= 6) {
                // OR Dn,<ea>: opmode 4/5/6 = .B/.W/.L (sizes 1/2/4).
                u8 osz = static_cast<u8>(1u << (opmode - 4));
                in.mnemonic = Mnemonic::Or;
                in.size = osz;
                in.sized = true;
                in.a.kind = EaKind::Dn;
                in.a.reg = dn;
                if (!decodeEa(c, eaMode, eaReg, osz, in.b, false, true, err))
                    return fail(DecodeStatus::Unknown, err.c_str(), in);
                return finish(c, in);
            }
            if (opmode == 7) {
                in.mnemonic = Mnemonic::DivS;
                in.size = 2;
                in.sized = true;
                if (!decodeSrc(2, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            return fail(DecodeStatus::Unknown, "unhandled line 8 opmode", in);
        }

        if (line == 9) {
            if (opmode <= 2) {
                in.mnemonic = Mnemonic::Sub;
                in.size = sz;
                in.sized = true;
                if (!decodeSrc(sz, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            if (opmode == 3) {
                in.mnemonic = Mnemonic::SubA;
                in.size = 2;
                in.sized = true;
                if (!decodeSrc(2, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::An;
                in.b.reg = dn;
                return finish(c, in);
            }
            if ((op & 0xF130) == 0x9100 && opmode < 7) {
                u8 xsz = static_cast<u8>(1u << (opmode - 4));
                in.mnemonic = Mnemonic::SubX;
                in.size = xsz;
                in.sized = true;
                in.reg = static_cast<u8>(op & 7);
                if (op & 0x0008) {
                    in.a.kind = EaKind::PreDec;
                    in.a.reg = static_cast<u8>(op & 7);
                    in.b.kind = EaKind::PreDec;
                    in.b.reg = dn;
                } else {
                    in.a.kind = EaKind::Dn;
                    in.a.reg = static_cast<u8>(op & 7);
                    in.b.kind = EaKind::Dn;
                    in.b.reg = dn;
                }
                return finish(c, in);
            }
            if (opmode == 7) {
                in.mnemonic = Mnemonic::SubA;
                in.size = 4;
                in.sized = true;
                if (!decodeSrc(4, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::An;
                in.b.reg = dn;
                return finish(c, in);
            }
            if (opmode >= 4 && opmode <= 6) {
                // SUB Dn,<ea> (the register/memory forms of SUBX were handled above).
                u8 osz = static_cast<u8>(1u << (opmode - 4));
                in.mnemonic = Mnemonic::Sub;
                in.size = osz;
                in.sized = true;
                in.a.kind = EaKind::Dn;
                in.a.reg = dn;
                if (!decodeEa(c, eaMode, eaReg, osz, in.b, false, true, err))
                    return fail(DecodeStatus::Unknown, err.c_str(), in);
                return finish(c, in);
            }
            return fail(DecodeStatus::Unknown, "unhandled line 9 opmode", in);
        }

        if (line == 0xB) {
            if (opmode <= 2) {
                in.mnemonic = Mnemonic::Cmp;
                in.size = sz;
                in.sized = true;
                if (!decodeSrc(sz, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            if (opmode == 3) {
                in.mnemonic = Mnemonic::CmpA;
                in.size = 2;
                in.sized = true;
                if (!decodeSrc(2, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::An;
                in.b.reg = dn;
                return finish(c, in);
            }
            if ((op & 0xF138) == 0xB108 && opmode < 7) {
                u8 msz = static_cast<u8>(1u << (opmode - 4));
                in.mnemonic = Mnemonic::CmpM;
                in.size = msz;
                in.sized = true;
                in.a.kind = EaKind::PostInc;
                in.a.reg = static_cast<u8>(op & 7);
                in.b.kind = EaKind::PostInc;
                in.b.reg = dn;
                return finish(c, in);
            }
            if (opmode >= 4 && opmode <= 6) {
                u8 osz = static_cast<u8>(1u << (opmode - 4));
                in.mnemonic = Mnemonic::Eor;
                in.size = osz;
                in.sized = true;
                in.a.kind = EaKind::Dn;
                in.a.reg = dn;
                if (!decodeEa(c, eaMode, eaReg, osz, in.b, false, true, err))
                    return fail(DecodeStatus::Unknown, err.c_str(), in);
                return finish(c, in);
            }
            if (opmode == 7) {
                in.mnemonic = Mnemonic::CmpA;
                in.size = 4;
                in.sized = true;
                if (!decodeSrc(4, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::An;
                in.b.reg = dn;
                return finish(c, in);
            }
            return fail(DecodeStatus::Unknown, "unhandled line B opmode", in);
        }

        if (line == 0xC) {
            // EXG encodings share the line-C space with AND/ABCD.
            if ((op & 0xF1F8) == 0xC140 || (op & 0xF1F8) == 0xC148 || (op & 0xF1F8) == 0xC188) {
                in.mnemonic = Mnemonic::Exg;
                in.size = 4;
                in.sized = true;
                u8 rx = static_cast<u8>((op >> 9) & 7);
                u8 ry = static_cast<u8>(op & 7);
                if ((op & 0xF1F8) == 0xC140) {
                    in.a.kind = EaKind::Dn;
                    in.a.reg = rx;
                    in.b.kind = EaKind::Dn;
                    in.b.reg = ry;
                } else if ((op & 0xF1F8) == 0xC148) {
                    in.a.kind = EaKind::An;
                    in.a.reg = rx;
                    in.b.kind = EaKind::An;
                    in.b.reg = ry;
                } else {
                    in.a.kind = EaKind::Dn;
                    in.a.reg = rx;
                    in.b.kind = EaKind::An;
                    in.b.reg = ry;
                }
                return finish(c, in);
            }
            if (opmode <= 2) {
                in.mnemonic = Mnemonic::And;
                in.size = sz;
                in.sized = true;
                if (!decodeSrc(sz, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            if (opmode == 3) {
                in.mnemonic = Mnemonic::MulU;
                in.size = 2;
                in.sized = true;
                if (!decodeSrc(2, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            if ((op & 0xF1F0) == 0xC100) {
                in.mnemonic = Mnemonic::Abcd;
                in.size = 1;
                in.sized = true;
                in.reg = static_cast<u8>(op & 7);
                if (op & 0x0008) {
                    in.a.kind = EaKind::PreDec;
                    in.a.reg = static_cast<u8>(op & 7);
                    in.b.kind = EaKind::PreDec;
                    in.b.reg = dn;
                } else {
                    in.a.kind = EaKind::Dn;
                    in.a.reg = static_cast<u8>(op & 7);
                    in.b.kind = EaKind::Dn;
                    in.b.reg = dn;
                }
                return finish(c, in);
            }
            if (opmode >= 4 && opmode <= 6) {
                u8 osz = static_cast<u8>(1u << (opmode - 4));
                in.mnemonic = Mnemonic::And;
                in.size = osz;
                in.sized = true;
                in.a.kind = EaKind::Dn;
                in.a.reg = dn;
                if (!decodeEa(c, eaMode, eaReg, osz, in.b, false, true, err))
                    return fail(DecodeStatus::Unknown, err.c_str(), in);
                return finish(c, in);
            }
            if (opmode == 7) {
                in.mnemonic = Mnemonic::MulS;
                in.size = 2;
                in.sized = true;
                if (!decodeSrc(2, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
                return finish(c, in);
            }
            return fail(DecodeStatus::Unknown, "unhandled line C opmode", in);
        }

        // line == 0xD
        if (opmode <= 2) {
            in.mnemonic = Mnemonic::Add;
            in.size = sz;
            in.sized = true;
            if (!decodeSrc(sz, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
            in.b.kind = EaKind::Dn;
            in.b.reg = dn;
            return finish(c, in);
        }
        if (opmode == 3) {
            in.mnemonic = Mnemonic::AddA;
            in.size = 2;
            in.sized = true;
            if (!decodeSrc(2, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
            in.b.kind = EaKind::An;
            in.b.reg = dn;
            return finish(c, in);
        }
        if ((op & 0xF130) == 0xD100 && opmode < 7) {
            u8 xsz = static_cast<u8>(1u << (opmode - 4));
            in.mnemonic = Mnemonic::AddX;
            in.size = xsz;
            in.sized = true;
            in.reg = static_cast<u8>(op & 7);
            if (op & 0x0008) {
                in.a.kind = EaKind::PreDec;
                in.a.reg = static_cast<u8>(op & 7);
                in.b.kind = EaKind::PreDec;
                in.b.reg = dn;
            } else {
                in.a.kind = EaKind::Dn;
                in.a.reg = static_cast<u8>(op & 7);
                in.b.kind = EaKind::Dn;
                in.b.reg = dn;
            }
            return finish(c, in);
        }
        if (opmode >= 4 && opmode <= 6) {
            u8 osz = static_cast<u8>(1u << (opmode - 4));
            in.mnemonic = Mnemonic::Add;
            in.size = osz;
            in.sized = true;
            in.a.kind = EaKind::Dn;
            in.a.reg = dn;
            if (!decodeEa(c, eaMode, eaReg, osz, in.b, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        if (opmode == 7) {
            in.mnemonic = Mnemonic::AddA;
            in.size = 4;
            in.sized = true;
            if (!decodeSrc(4, true, false)) return fail(DecodeStatus::Unknown, err.c_str(), in);
            in.b.kind = EaKind::An;
            in.b.reg = dn;
            return finish(c, in);
        }
        return fail(DecodeStatus::Unknown, "unhandled line D opmode", in);
    }

    if (line == 0xE) {
        if (((op >> 6) & 3) == 3) {
            // Memory shift/rotate form.
            u16 type = (op >> 9) & 3;
            bool left = (op & 0x0100) != 0;
            in.mnemonic = shiftMnemonic(type, left);
            in.size = 2;
            in.sized = true;
            if (!decodeEa(c, (op >> 3) & 7, op & 7, 2, in.a, false, true, err))
                return fail(DecodeStatus::Unknown, err.c_str(), in);
            return finish(c, in);
        }
        u8 sz = 1u << ((op >> 6) & 3);
        bool left = (op & 0x0100) != 0;
        u16 type = (op >> 3) & 3;
        in.mnemonic = shiftMnemonic(type, left);
        in.size = sz;
        in.sized = true;
        in.reg = static_cast<u8>((op >> 9) & 7);
        if (!(op & 0x0020)) {
            in.immediate = (op >> 9) & 7;
            if (in.immediate == 0) in.immediate = 8;
        }
        in.a.kind = EaKind::Dn;
        in.a.reg = static_cast<u8>(op & 7);
        return finish(c, in);
    }

    // Line-A / Line-F emulator instructions: genuine 68000 exceptions
    // (vectors 10/11) with the instruction's own address pushed as the
    // return PC, so handlers resume at the next instruction by doing
    // ADDQ #2 to the stacked PC (Warrior of Rome II's system library
    // calls its services this way; without them the game dies on
    // vector 4 during init and reboot-loops black).
    if (line == 0xA) {
        in.mnemonic = Mnemonic::LineA;
        in.vector = 10;
        return finish(c, in);
    }
    if (line == 0xF) {
        in.mnemonic = Mnemonic::LineF;
        in.vector = 11;
        return finish(c, in);
    }

    return fail(DecodeStatus::Unknown, "unknown instruction", in);
}

const char* mnemonicName(Mnemonic m) {
    switch (m) {
    case Mnemonic::Illegal: return "ILLEGAL";
    case Mnemonic::Move: return "MOVE";
    case Mnemonic::MoveA: return "MOVEA";
    case Mnemonic::MoveQ: return "MOVEQ";
    case Mnemonic::MoveM: return "MOVEM";
    case Mnemonic::MoveP: return "MOVEP";
    case Mnemonic::MoveFromSR: return "MOVE SR";
    case Mnemonic::MoveFromCCR: return "MOVE CCR";
    case Mnemonic::MoveToSR: return "MOVE SR";
    case Mnemonic::MoveToCCR: return "MOVE CCR";
    case Mnemonic::MoveUSP: return "MOVE USP";
    case Mnemonic::Exg: return "EXG";
    case Mnemonic::Add: return "ADD";
    case Mnemonic::AddA: return "ADDA";
    case Mnemonic::AddI: return "ADDI";
    case Mnemonic::AddQ: return "ADDQ";
    case Mnemonic::AddX: return "ADDX";
    case Mnemonic::Sub: return "SUB";
    case Mnemonic::SubA: return "SUBA";
    case Mnemonic::SubI: return "SUBI";
    case Mnemonic::SubQ: return "SUBQ";
    case Mnemonic::SubX: return "SUBX";
    case Mnemonic::Cmp: return "CMP";
    case Mnemonic::CmpA: return "CMPA";
    case Mnemonic::CmpI: return "CMPI";
    case Mnemonic::CmpM: return "CMPM";
    case Mnemonic::And: return "AND";
    case Mnemonic::AndI: return "ANDI";
    case Mnemonic::AndIToCCR: return "ANDI CCR";
    case Mnemonic::AndIToSR: return "ANDI SR";
    case Mnemonic::Or: return "OR";
    case Mnemonic::OrI: return "ORI";
    case Mnemonic::OrIToCCR: return "ORI CCR";
    case Mnemonic::OrIToSR: return "ORI SR";
    case Mnemonic::Eor: return "EOR";
    case Mnemonic::EorI: return "EORI";
    case Mnemonic::EorIToCCR: return "EORI CCR";
    case Mnemonic::EorIToSR: return "EORI SR";
    case Mnemonic::Neg: return "NEG";
    case Mnemonic::NegX: return "NEGX";
    case Mnemonic::Not: return "NOT";
    case Mnemonic::Clr: return "CLR";
    case Mnemonic::Tst: return "TST";
    case Mnemonic::Ext: return "EXT";
    case Mnemonic::Swap: return "SWAP";
    case Mnemonic::MulU: return "MULU";
    case Mnemonic::MulS: return "MULS";
    case Mnemonic::DivU: return "DIVU";
    case Mnemonic::DivS: return "DIVS";
    case Mnemonic::Abcd: return "ABCD";
    case Mnemonic::Sbcd: return "SBCD";
    case Mnemonic::Nbcd: return "NBCD";
    case Mnemonic::Tas: return "TAS";
    case Mnemonic::Btst: return "BTST";
    case Mnemonic::Bset: return "BSET";
    case Mnemonic::Bclr: return "BCLR";
    case Mnemonic::Bchg: return "BCHG";
    case Mnemonic::Asl: return "ASL";
    case Mnemonic::Asr: return "ASR";
    case Mnemonic::Lsl: return "LSL";
    case Mnemonic::Lsr: return "LSR";
    case Mnemonic::Rol: return "ROL";
    case Mnemonic::Ror: return "ROR";
    case Mnemonic::Roxl: return "ROXL";
    case Mnemonic::Roxr: return "ROXR";
    case Mnemonic::Bcc: return "BCC";
    case Mnemonic::Bra: return "BRA";
    case Mnemonic::Bsr: return "BSR";
    case Mnemonic::DBcc: return "DBcc";
    case Mnemonic::Scc: return "Scc";
    case Mnemonic::Jmp: return "JMP";
    case Mnemonic::Jsr: return "JSR";
    case Mnemonic::Rts: return "RTS";
    case Mnemonic::Rte: return "RTE";
    case Mnemonic::Rtr: return "RTR";
    case Mnemonic::Link: return "LINK";
    case Mnemonic::Unlk: return "UNLK";
    case Mnemonic::Pea: return "PEA";
    case Mnemonic::Lea: return "LEA";
    case Mnemonic::Nop: return "NOP";
    case Mnemonic::Stop: return "STOP";
    case Mnemonic::Trap: return "TRAP";
    case Mnemonic::TrapV: return "TRAPV";
    case Mnemonic::LineA: return "LINE-A";
    case Mnemonic::LineF: return "LINE-F";
    case Mnemonic::Reset: return "RESET";
    case Mnemonic::Chk: return "CHK";
    default: return "?";
    }
}

const char* conditionName(Condition c) {
    static const char* names[16] = { "T", "F", "HI", "LS", "CC", "CS", "NE", "EQ",
                                     "VC", "VS", "PL", "MI", "GE", "LT", "GT", "LE" };
    return names[static_cast<unsigned>(c) & 15];
}

char sizeSuffix(u8 size) {
    switch (size) {
    case 1: return 'B';
    case 2: return 'W';
    case 4: return 'L';
    default: return '\0';
    }
}

u32 estimateCycles(const Insn& in) {
    auto eaCost = [](const Ea& e, bool write) -> u32 {
        u32 base = 0;
        switch (e.kind) {
        case EaKind::Dn:
        case EaKind::An: base = 0; break;
        case EaKind::Indirect: base = 4; break;
        case EaKind::PostInc: base = 4; break;
        case EaKind::PreDec: base = 6; break;
        case EaKind::Disp: base = 8; break;
        case EaKind::Index: base = 10; break;
        case EaKind::AbsW: base = 8; break;
        case EaKind::AbsL: base = 12; break;
        case EaKind::PcDisp: base = 8; break;
        case EaKind::PcIndex: base = 10; break;
        case EaKind::Imm: base = 4; break;
        default: base = 0; break;
        }
        if (write && e.isMemory()) base += 4;
        return base;
    };
    switch (in.mnemonic) {
    case Mnemonic::Move:
        return 4 + eaCost(in.a, false) + eaCost(in.b, true);
    case Mnemonic::MoveA: return 4 + eaCost(in.a, false);
    case Mnemonic::MoveQ: return 4;
    case Mnemonic::Add:
    case Mnemonic::Sub:
    case Mnemonic::And:
    case Mnemonic::Or:
    case Mnemonic::Eor:
    case Mnemonic::Cmp:
        return 4 + eaCost(in.a, false) + (in.a.isMemory() ? 4 : 0);
    case Mnemonic::AddI:
    case Mnemonic::SubI:
    case Mnemonic::AndI:
    case Mnemonic::OrI:
    case Mnemonic::EorI:
    case Mnemonic::CmpI:
        return 8 + eaCost(in.a, true);
    case Mnemonic::AddQ:
    case Mnemonic::SubQ:
        return 4 + (in.a.isMemory() ? 8 : 0);
    case Mnemonic::AddX:
    case Mnemonic::SubX: return 4;
    case Mnemonic::Clr:
    case Mnemonic::Neg:
    case Mnemonic::NegX:
    case Mnemonic::Not:
    case Mnemonic::Tst:
        return 4 + eaCost(in.a, true);
    case Mnemonic::Ext:
    case Mnemonic::Swap: return 4;
    case Mnemonic::MulU:
    case Mnemonic::MulS: return 70 + eaCost(in.a, false);
    case Mnemonic::DivU:
    case Mnemonic::DivS: return 140 + eaCost(in.a, false);
    case Mnemonic::Lea: return 4 + eaCost(in.a, false);
    case Mnemonic::Pea: return 12 + eaCost(in.a, false);
    case Mnemonic::Jmp: return 8 + eaCost(in.a, false);
    case Mnemonic::Jsr: return 16 + eaCost(in.a, false);
    case Mnemonic::Rts: return 16;
    case Mnemonic::Rte: return 20;
    case Mnemonic::Rtr: return 20;
    case Mnemonic::Link: return 16;
    case Mnemonic::Unlk: return 12;
    case Mnemonic::Bra: return 10;
    case Mnemonic::Bsr: return 18;
    case Mnemonic::Bcc: return 10;
    case Mnemonic::DBcc: return 10;
    case Mnemonic::Scc: return 4 + (in.a.isMemory() ? 4 : 0);
    case Mnemonic::MoveM: return 8 + 8u * static_cast<u32>(std::popcount(in.regMask));
    case Mnemonic::Stop: return 4;
    case Mnemonic::Trap: return 34;
    case Mnemonic::TrapV: return 4;
    case Mnemonic::LineA:
    case Mnemonic::LineF: return 34;
    case Mnemonic::Chk: return 10 + eaCost(in.a, false);
    case Mnemonic::Nop: return 4;
    case Mnemonic::Reset: return 132;
    case Mnemonic::Tas: return 6 + eaCost(in.a, true);
    default: return 8;
    }
}

} // namespace RetroRecomp::m68k
