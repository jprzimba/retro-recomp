#pragma once
// SNES 65C816 recompilation IR (baseline).
//
// The block builder resolves instruction encodings, addressing modes and
// M/X-dependent widths at compile time. Blocks end at any control-flow
// instruction, width-changing instruction (REP/SEP/XCE/PLP) or the size cap,
// so the M/X/E width state is constant for the whole block. The x64 backend
// consumes these blocks; the reference 65C816 interpreter
// (`snes/cpu/interp.*`) is the differential oracle.
//
// This is the first IR tier: each operation carries its decoded 65C816
// semantics; inlining hot operations directly in machine code is the planned
// optimisation (docs/SNES_ARCHITECTURE.md).
#include "common/types.h"
#include "snes/cpu/decoder.h"
#include <string>
#include <vector>

namespace RetroRecomp::snes {

class SnesBus;

struct SnesIrInsn {
    u32 address = 0; // 24-bit PBR:PC of the instruction
    SnesInsn insn;
};

struct SnesIrBlock {
    u32 start = 0;      // 24-bit PBR:PC
    u8 pbr = 0;
    u16 pc = 0;
    bool e = false;
    bool m16 = false;
    bool x16 = false;
    u32 cycles = 0;
    u32 guestBytes = 0;
    bool endsBlock = false; // last instruction ends the block (control/width)
    std::vector<SnesIrInsn> code;
};

// Decodes a basic block starting at PBR:PC for the given width state.
bool buildSnesIrBlock(const SnesBus& bus, u8 pbr, u16 pc, bool e, bool m16, bool x16,
                      SnesIrBlock& out, std::string* error = nullptr);

// Human-readable IR/instruction listing (diagnostics).
std::string dumpSnesIr(const SnesIrBlock& block);

// True when the instruction ends a block in the baseline JIT (control flow,
// width change, wait/stop, block move).
bool snesIrEndsBlock(const SnesInsn& insn);

} // namespace RetroRecomp::snes
