#pragma once
#include "megadrive/recompiler/m68k/decoder.h"
#include "megadrive/recompiler/ir/ir.h"

namespace RetroRecomp::ir {

struct BuildOptions {
    u32 maxInstructions = 48;
    u32 maxBytes = 512;
};

struct BuildResult {
    bool ok = false;
    std::string error;
    Block block;
};

// Decode and translate one basic block starting at `start`.
// The block ends at control flow, after maxInstructions/maxBytes, or on an
// invalid instruction. In the latter case ok=false and no block is produced.
BuildResult buildBlock(const u8* rom, size_t romSize, u32 start, const BuildOptions& opts = {},
                       u32 memBase = 0);

} // namespace RetroRecomp::ir
