#include "megadrive/recompiler/m68k/analysis.h"
#include "common/log.h"
#include <algorithm>
#include <deque>
#include <sstream>
#include <iomanip>

namespace RetroRecomp::m68k {

AnalysisResult analyzeRom(const Rom& rom) {
    AnalysisResult r;
    if (rom.data.size() < 0x200 || (rom.data.size() & 1)) {
        r.error = "ROM image is too small or not word-aligned";
        return r;
    }
    r.byteKinds.assign(rom.data.size(), 0);
    r.entryPoint = rom.read32(4);
    r.resetSp = rom.read32(0);
    if (r.entryPoint < kMinRomCodeAddress || r.entryPoint >= rom.size()) {
        r.error = "reset vector is outside the ROM";
        return r;
    }

    std::deque<u32> work;
    std::set<u32> seen;
    auto enqueue = [&](u32 a) {
        a &= 0x00FFFFFF;
        if (a >= rom.size() || (a & 1)) return;
        if (uint32_t(a) < kMinRomCodeAddress) return;
        if (seen.insert(a).second) work.push_back(a);
    };

    enqueue(r.entryPoint);
    // Exception vectors 2..63 point at handlers. Only follow vectors that
    // land inside ROM; uninitialized vectors commonly point at the entry.
    for (u32 v = 2; v < 64; ++v) {
        u32 a = rom.read32(v * 4);
        if (a >= kMinRomCodeAddress && a < rom.size() && !(a & 1)) enqueue(a);
    }

    std::set<u32> blocks;
    blocks.insert(r.entryPoint);

    u32 guard = 0;
    while (!work.empty()) {
        u32 pc = work.front();
        work.pop_front();
        if (++guard > 4'000'000) {
            r.issues.push_back({ pc, "analysis-limit", "recursive descent limit reached" });
            break;
        }
        bool terminate = false;
        int sequential = 0;
        while (!terminate) {
            if (pc >= rom.size() || pc < kMinRomCodeAddress || (pc & 1)) break;
            if (r.byteKinds[pc] == 1) break; // already decoded basic block
            DecodeOutcome o = decode(rom.data.data(), rom.data.size(), pc);
            const Insn& in = o.insn;
            if (o.status == DecodeStatus::Truncated) {
                r.truncated++;
                r.issues.push_back({ pc, "truncated", o.message });
                break;
            }
            if (o.status == DecodeStatus::Unsupported || o.status == DecodeStatus::Unknown) {
                r.unsupported++;
                if (r.issues.size() < 2000)
                    r.issues.push_back({ pc, o.status == DecodeStatus::Unsupported ? "unsupported" : "invalid", o.message });
                break;
            }
            u32 len = in.length ? in.length : 2;
            if (pc + len > rom.size()) {
                r.truncated++;
                break;
            }
            // A previously decoded instruction whose start is not this PC means
            // we would split an instruction. Report it and stop.
            bool overlap = false;
            for (u32 i = 1; i < len; ++i)
                if (r.byteKinds[pc + i] == 1) overlap = true;
            if (overlap) {
                r.issues.push_back({ pc, "overlap", "control flow enters the middle of an instruction" });
                break;
            }
            r.byteKinds[pc] = 1;
            for (u32 i = 1; i < len; ++i) r.byteKinds[pc + i] = 2;
            r.codeBytes += len;
            r.instructions++;
            r.instructionBytes += len;
            r.mnemonicCounts[mnemonicName(in.mnemonic)]++;

            auto target = [&](u32 t) {
                if (t < rom.size() && t >= kMinRomCodeAddress && !(t & 1)) {
                    blocks.insert(t);
                    enqueue(t);
                }
            };

            switch (in.mnemonic) {
            case Mnemonic::Bra:
                target(in.target);
                terminate = true;
                break;
            case Mnemonic::Bsr:
                target(in.target);
                break;
            case Mnemonic::Bcc:
                target(in.target);
                break;
            case Mnemonic::DBcc:
                target(in.target);
                break;
            case Mnemonic::Jsr:
                if (in.a.kind == EaKind::AbsW || in.a.kind == EaKind::AbsL ||
                    in.a.kind == EaKind::PcDisp || in.a.kind == EaKind::PcIndex) {
                    target(in.a.value);
                } else {
                    r.indirectJumpSites.push_back(pc);
                }
                break;
            case Mnemonic::Jmp:
                if (in.a.kind == EaKind::AbsW || in.a.kind == EaKind::AbsL ||
                    in.a.kind == EaKind::PcDisp || in.a.kind == EaKind::PcIndex) {
                    target(in.a.value);
                } else {
                    r.indirectJumpSites.push_back(pc);
                }
                terminate = true;
                break;
            case Mnemonic::Rts:
            case Mnemonic::Rte:
            case Mnemonic::Rtr:
            case Mnemonic::Trap:
            case Mnemonic::TrapV:
            case Mnemonic::Illegal:
            case Mnemonic::Stop:
                terminate = true;
                break;
            case Mnemonic::LineA:
            case Mnemonic::LineF:
                // Handlers return to the next instruction (they adjust
                // the stacked PC by +2), so the fallthrough is a real
                // continuation; the handler itself is seeded from the
                // vector table above.
                target(pc + len);
                terminate = true;
                break;
            default:
                break;
            }
            pc += len;
            if (++sequential > 4096) {
                // Extremely long fall-through run: split into a synthetic block
                // to keep block sizes and compilation times bounded.
                blocks.insert(pc);
                break;
            }
        }
    }

    for (u32 b : blocks)
        if (b < rom.size() && r.byteKinds[b]) r.blockStarts.push_back(b);
    std::sort(r.blockStarts.begin(), r.blockStarts.end());
    r.blockStarts.erase(std::unique(r.blockStarts.begin(), r.blockStarts.end()), r.blockStarts.end());
    std::sort(r.indirectJumpSites.begin(), r.indirectJumpSites.end());
    r.indirectJumpSites.erase(std::unique(r.indirectJumpSites.begin(), r.indirectJumpSites.end()),
                              r.indirectJumpSites.end());
    r.codeCoveragePercent = rom.size() ? (100.0 * r.codeBytes / rom.size()) : 0.0;
    r.ok = r.instructions > 0 && r.unsupported == 0;
    r.reportText = formatAnalysisReport(r, rom);
    return r;
}

std::string formatAnalysisReport(const AnalysisResult& r, const Rom& rom) {
    std::ostringstream os;
    os << "Mega Drive ROM analysis\n";
    os << "=======================\n";
    os << "ROM:              " << rom.fileName << "\n";
    os << "ROM size:         " << rom.size() << " bytes\n";
    os << "SHA-256:          " << rom.sha256 << "\n";
    os << "Entry point:      $" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << r.entryPoint << std::dec << "\n";
    os << "Initial SP:       $" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << r.resetSp << std::dec << "\n";
    os << "Instructions:     " << r.instructions << "\n";
    os << "Code bytes:       " << r.codeBytes << " (" << std::fixed << std::setprecision(2)
       << r.codeCoveragePercent << "% of image)\n";
    os << "Basic blocks:     " << r.blockStarts.size() << "\n";
    os << "Indirect jumps:   " << r.indirectJumpSites.size() << "\n";
    os << "Unsupported:      " << r.unsupported << "\n";
    os << "Truncated:        " << r.truncated << "\n";
    os << "Analysis status:  " << (r.ok ? "COMPLETE" : "INCOMPLETE") << "\n";
    os << "\nInstruction histogram:\n";
    std::vector<std::pair<std::string, u32>> hist(r.mnemonicCounts.begin(), r.mnemonicCounts.end());
    std::sort(hist.begin(), hist.end(), [](auto& a, auto& b) { return a.second > b.second; });
    for (auto& [name, count] : hist)
        os << "  " << std::left << std::setw(14) << std::setfill(' ') << name
           << std::right << count << "\n";
    if (!r.issues.empty()) {
        os << "\nIssues (first " << std::min<size_t>(r.issues.size(), 50) << "):\n";
        size_t n = 0;
        for (auto& i : r.issues) {
            if (n++ >= 50) break;
            os << "  $" << std::hex << std::uppercase << std::setw(6) << std::setfill('0') << i.address
               << std::dec << "  " << i.kind << ": " << i.detail << "\n";
        }
    }
    return os.str();
}

} // namespace RetroRecomp::m68k
