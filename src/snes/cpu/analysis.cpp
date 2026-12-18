#include "snes/cpu/analysis.h"
#include "snes/bus.h"
#include <deque>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace RetroRecomp::snes {
namespace {

struct WorkItem {
    u32 address = 0; // 24-bit PBR:PC
    bool m16 = false;
    bool x16 = false;
    bool isEntry = false;
};

struct WidthState {
    bool m16 = false;
    bool x16 = false;
    bool seen8 = false;
    bool seen16 = false;
};

u64 widthKey(u32 address, bool m16, bool x16) {
    return static_cast<u64>(address) | (m16 ? (1ull << 32) : 0) | (x16 ? (1ull << 33) : 0);
}

} // namespace

SnesAnalysisResult analyzeSnesRom(const SnesBus& bus, u32 maxInstructions) {
    SnesAnalysisResult result;
    std::unordered_set<u64> decodedWidths;
    std::unordered_set<u32> uniqueInstructions;
    std::set<u32> entrySet;
    std::deque<WorkItem> work;

    auto enqueue = [&](u32 address, bool m16, bool x16, bool isEntry) {
        address &= 0xFFFFu | (0xFFu << 16);
        work.push_back({address, m16, x16, isEntry});
    };

    auto readVector = [&](u8 vectorLow) -> u16 { return bus.readRom16(0x00FF00u | vectorLow); };
    auto isRom = [&](u32 a) {
        u32 off = 0;
        return bus.romOffset(a, off);
    };

    // Seeds. Vector slots: native COP/BRK/NMI/IRQ and emulation COP/NMI/RESET/IRQ.
    const u8 vectors[] = {0xE4, 0xE6, 0xEA, 0xEE, 0xF4, 0xFA, 0xFC, 0xFE};
    for (u8 v : vectors) {
        const u16 target = readVector(v);
        u32 offset = 0;
        if (target != 0 && bus.romOffset(static_cast<u32>(target), offset)) {
            // Vector entries are assumed 8-bit at entry: the reset state is
            // emulation mode (8-bit) and handlers usually set widths at once.
            enqueue(static_cast<u32>(target), false, false, true);
        }
    }

    while (!work.empty()) {
        WorkItem item = work.front();
        work.pop_front();

        // Run until control flow leaves the straight-line path.
        u32 address = item.address;
        bool m16 = item.m16;
        bool x16 = item.x16;
        bool first = item.isEntry;
        while (true) {
            if (first) {
                if (entrySet.insert(address).second) {
                    result.entries.push_back(address);
                    ++result.blockEntries;
                }
                first = false;
            }
            const u64 key = widthKey(address, m16, x16);
            if (decodedWidths.count(key)) break;
            if (uniqueInstructions.size() >= maxInstructions) {
                result.issues.push_back({address, "analysis instruction cap reached"});
                result.complete = false;
                goto done;
            }
            decodedWidths.insert(key);

            const u8 pbr = static_cast<u8>(address >> 16);
            const u16 pc = static_cast<u16>(address & 0xFFFF);
            const SnesDecodeOutcome dec = decodeSnesAt(bus, pbr, pc, m16, x16);
            if (!dec.ok) {
                result.issues.push_back({address, dec.error});
                break;
            }
            const SnesInsn& insn = dec.insn;
            if (uniqueInstructions.insert(address).second) {
                ++result.instructions;
                result.codeBytes += insn.length;
            }

            const u32 next = (static_cast<u32>(pbr) << 16) | static_cast<u16>(pc + insn.length);
            const u32 branchTarget = (static_cast<u32>(pbr) << 16) |
                                     static_cast<u16>(pc + insn.length + insn.displacement);

            switch (insn.mnemonic) {
            case SnesMnemonic::Rep:
                // REP #$20 clears the M flag -> 16-bit accumulator (m16=true).
                if (insn.operand & 0x20) m16 = true;
                if (insn.operand & 0x10) x16 = true;
                break;
            case SnesMnemonic::Sep:
                // SEP #$20 sets the M flag -> 8-bit accumulator (m16=false).
                if (insn.operand & 0x20) m16 = false;
                if (insn.operand & 0x10) x16 = false;
                break;
            default:
                break;
            }

            // Control flow.
            bool followFallthrough = true;
            switch (insn.mnemonic) {
            case SnesMnemonic::Bpl:
            case SnesMnemonic::Bmi:
            case SnesMnemonic::Bvc:
            case SnesMnemonic::Bvs:
            case SnesMnemonic::Bcc:
            case SnesMnemonic::Bcs:
            case SnesMnemonic::Bne:
            case SnesMnemonic::Beq: {
                u32 off = 0;
                if (bus.romOffset(branchTarget, off)) enqueue(branchTarget, m16, x16, true);
                address = next;
                continue;
            }
            case SnesMnemonic::Bra: {
                u32 off = 0;
                if (bus.romOffset(branchTarget, off)) enqueue(branchTarget, m16, x16, true);
                followFallthrough = false;
                break;
            }
            case SnesMnemonic::Brl: {
                u32 off = 0;
                if (bus.romOffset(branchTarget, off)) enqueue(branchTarget, m16, x16, true);
                followFallthrough = false;
                break;
            }
            case SnesMnemonic::Jmp:
                if (insn.mode == SnesAddrMode::Absolute) {
                    const u32 target = (static_cast<u32>(pbr) << 16) | static_cast<u16>(insn.operand);
                    u32 off = 0;
                    if (bus.romOffset(target, off)) enqueue(target, m16, x16, true);
                } else {
                    ++result.indirectSites;
                    result.indirect.push_back(address);
                }
                followFallthrough = false;
                break;
            case SnesMnemonic::Jml:
                if (insn.mode == SnesAddrMode::AbsoluteLong) {
                    const u32 target = insn.operand & 0xFFFFFF;
                    u32 off = 0;
                    if (bus.romOffset(target, off)) enqueue(target, m16, x16, true);
                } else {
                    ++result.indirectSites;
                    result.indirect.push_back(address);
                }
                followFallthrough = false;
                break;
            case SnesMnemonic::Jsr:
                if (insn.mode == SnesAddrMode::Absolute) {
                    const u32 target = (static_cast<u32>(pbr) << 16) | static_cast<u16>(insn.operand);
                    u32 off = 0;
                    if (bus.romOffset(target, off)) enqueue(target, m16, x16, true);
                } else {
                    ++result.indirectSites;
                    result.indirect.push_back(address);
                }
                // The return point is the next instruction: blocks split here.
                if (isRom(next)) enqueue(next, m16, x16, true);
                followFallthrough = false;
                break;
            case SnesMnemonic::Jsl: {
                const u32 target = insn.operand & 0xFFFFFF;
                u32 off = 0;
                if (bus.romOffset(target, off)) enqueue(target, m16, x16, true);
                if (isRom(next)) enqueue(next, m16, x16, true);
                followFallthrough = false;
                break;
            }
            case SnesMnemonic::Rts:
            case SnesMnemonic::Rtl:
            case SnesMnemonic::Rti:
            case SnesMnemonic::Brk:
            case SnesMnemonic::Cop:
            case SnesMnemonic::Stp:
                followFallthrough = false;
                break;
            default:
                break;
            }

            if (!followFallthrough) break;
            if (!isRom(next)) break;
            address = next;
        }
    }

done:
    result.complete = result.issues.empty();
    return result;
}

} // namespace RetroRecomp::snes
