#include "snes/recompiler/ir.h"
#include "snes/bus.h"
#include "snes/cpu/disasm.h"

namespace RetroRecomp::snes {

bool snesIrEndsBlock(const SnesInsn& insn) {
    switch (insn.mnemonic) {
    // Control-flow terminators.
    case SnesMnemonic::Bcc:
    case SnesMnemonic::Bcs:
    case SnesMnemonic::Beq:
    case SnesMnemonic::Bmi:
    case SnesMnemonic::Bne:
    case SnesMnemonic::Bpl:
    case SnesMnemonic::Bra:
    case SnesMnemonic::Brl:
    case SnesMnemonic::Bvc:
    case SnesMnemonic::Bvs:
    case SnesMnemonic::Jmp:
    case SnesMnemonic::Jml:
    case SnesMnemonic::Jsr:
    case SnesMnemonic::Jsl:
    case SnesMnemonic::Rts:
    case SnesMnemonic::Rtl:
    case SnesMnemonic::Rti:
    case SnesMnemonic::Brk:
    case SnesMnemonic::Cop:
    case SnesMnemonic::Wai:
    case SnesMnemonic::Stp:
    case SnesMnemonic::Mvn:
    case SnesMnemonic::Mvp:
    // Width-changing instructions end the block so the next block is
    // compiled for the new M/X/E state.
    case SnesMnemonic::Rep:
    case SnesMnemonic::Sep:
    case SnesMnemonic::Xce:
    case SnesMnemonic::Plp:
        return true;
    default:
        return false;
    }
}

bool buildSnesIrBlock(const SnesBus& bus, u8 pbr, u16 pc, bool e, bool m16, bool x16,
                      SnesIrBlock& out, std::string* error) {
    out = SnesIrBlock{};
    out.pbr = pbr;
    out.pc = pc;
    out.start = (static_cast<u32>(pbr) << 16) | pc;
    out.e = e;
    out.m16 = m16;
    out.x16 = x16;

    u16 cur = pc;
    u32 totalBytes = 0;
    while (out.code.size() < 64 && totalBytes < 512) {
        const SnesDecodeOutcome dec = decodeSnesAt(bus, pbr, cur, m16, x16);
        if (!dec.ok) {
            if (out.code.empty()) {
                if (error) *error = dec.error;
                return false;
            }
            break; // end the block before the undecodable bytes
        }
        SnesIrInsn entry;
        entry.address = (static_cast<u32>(pbr) << 16) | cur;
        entry.insn = dec.insn;
        out.code.push_back(entry);
        out.cycles += dec.insn.cycles;
        out.guestBytes += dec.insn.length;
        totalBytes += dec.insn.length;
        cur = static_cast<u16>(cur + dec.insn.length);
        if (snesIrEndsBlock(dec.insn)) {
            out.endsBlock = true;
            break;
        }
    }
    if (out.code.empty()) {
        if (error) *error = "no decodable instruction";
        return false;
    }
    return true;
}

std::string dumpSnesIr(const SnesIrBlock& block) {
    std::string out;
    char line[160];
    for (const SnesIrInsn& in : block.code) {
        std::snprintf(line, sizeof line, "%02X:%04X  %-10s %s\n", (in.address >> 16) & 0xFF,
                      in.address & 0xFFFF, snesMnemonicName(in.insn.mnemonic),
                      snesDisassemble(in.insn, static_cast<u16>(in.address & 0xFFFF)).c_str());
        out += line;
    }
    return out;
}

} // namespace RetroRecomp::snes
