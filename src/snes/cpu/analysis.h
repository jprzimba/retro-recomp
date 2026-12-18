#pragma once
// Recursive-descent static analysis of 65C816 ROM code.
//
// Seeds: the reset vector and the interrupt/exception vectors that point into
// ROM. Width tracking (M/X) starts from the reset emulation state (8-bit) and
// follows REP/SEP within each decoded path; PLP/RTI keep the tracked width (a
// documented heuristic - runtime JIT discovery fills the gaps).
#include "common/types.h"
#include "snes/cpu/decoder.h"
#include <string>
#include <vector>

namespace RetroRecomp::snes {

class SnesBus;

struct SnesAnalysisIssue {
    u32 address = 0; // 24-bit PBR:PC
    std::string message;
};

struct SnesAnalysisResult {
    u32 instructions = 0;   // unique instruction addresses decoded
    u32 blockEntries = 0;   // seeds + branch/jump/call targets
    u32 codeBytes = 0;      // sum of unique instruction lengths
    u32 indirectSites = 0;  // JMP/JML/JSR indirect instructions
    bool complete = false;  // no issues and no cap reached
    std::vector<u32> entries;       // 24-bit block entry addresses
    std::vector<SnesAnalysisIssue> issues;
    std::vector<u32> indirect;      // 24-bit addresses of indirect sites
};

// Analyzes the ROM mapped by `bus`. Capped at `maxInstructions` unique
// instructions to keep pathological images bounded.
SnesAnalysisResult analyzeSnesRom(const SnesBus& bus, u32 maxInstructions = 2000000);

} // namespace RetroRecomp::snes
