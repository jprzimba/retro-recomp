#pragma once
#include "megadrive/rom.h"
#include "megadrive/recompiler/m68k/decoder.h"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace RetroRecomp::m68k {

struct AnalysisIssue {
    u32 address = 0;
    std::string kind;
    std::string detail;
};

struct AnalysisResult {
    bool ok = false;
    std::string error;
    std::vector<u8> byteKinds;            // 0 unknown, 1 instruction start, 2 instruction body
    std::vector<u32> blockStarts;         // sorted basic-block entry points
    std::vector<u32> indirectJumpSites;   // JMP/JSR with computed target
    std::vector<AnalysisIssue> issues;
    std::map<std::string, u32> mnemonicCounts;
    u32 instructions = 0;
    u32 codeBytes = 0;
    u32 unsupported = 0;
    u32 truncated = 0;
    u32 entryPoint = 0;
    u32 resetSp = 0;
    u32 instructionBytes = 0;
    double codeCoveragePercent = 0.0;

    std::string reportText;
};

// Recursive-descent analysis starting from reset and exception vectors.
// Does not execute code; indirect jumps are reported, not followed.
AnalysisResult analyzeRom(const Rom& rom);
std::string formatAnalysisReport(const AnalysisResult& r, const Rom& rom);

} // namespace RetroRecomp::m68k
