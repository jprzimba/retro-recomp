#pragma once
// SNES native code cache (baseline JIT).
//
// Each basic block is compiled into a native x64 function
// `void block(SnesCpuState*)` using the Windows x64 ABI: RCX = state retained
// in R15 (same contract as the Mega Drive backend). PC updates and branch
// decisions are emitted natively; other operations call the semantic helper
// through `SnesCpuState::execHelper`, which keeps cached code relocatable.
// Blocks end at any control-flow or width-changing instruction, so the M/X/E
// variant is part of the block key and cache entry.
#include "snes/bus.h"
#include "snes/cpu/state.h"
#include "snes/rom.h"
#include "snes/recompiler/ir.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace RetroRecomp::snes {

struct SnesCompiledBlock {
    u32 start = 0;       // 24-bit PBR:PC
    u8 widthBits = 0;    // bit0 E, bit1 M16 (native), bit2 X16 (native)
    u32 fallthrough = 0; // 24-bit next instruction after the block
    bool fallsThrough = false;
    u32 cycles = 0;
    u32 guestBytes = 0;
    u32 irInstructions = 0;
    u32 codeSize = 0;
    bool ramCode = false;
    // Guest bytes copied at compile time for RAM-resident blocks. Before a
    // cached RAM block is reused, the JIT compares these with current WRAM so
    // self-modifying trampolines (Chrono Trigger's NMI jump table at $0500)
    // are recompiled instead of running stale native code.
    std::vector<u8> sourceBytes;
    std::vector<u8> codeCopy; // retained for cache save/load
    void* code = nullptr;
    using Fn = void (*)(SnesCpuState*);
    Fn fn() const { return reinterpret_cast<Fn>(code); }
};

struct SnesJitStats {
    u64 blocksCompiled = 0;
    u64 blocksExecuted = 0;
    u64 cacheBlocksLoaded = 0;
    u64 cacheBlocksSaved = 0;
    u64 guestInstructions = 0;
    u64 nativeBytes = 0;
    u64 compileFailures = 0;
};

struct SnesCacheResult {
    bool ok = false;
    u32 entries = 0;
    std::string error;
};

class SnesJit {
public:
    SnesJit();
    ~SnesJit();
    SnesJit(const SnesJit&) = delete;
    SnesJit& operator=(const SnesJit&) = delete;

    void init(SnesBus* bus, SnesCpuState* state);
    void reset();

    static u8 widthBitsFor(const SnesCpuState& s) {
        return static_cast<u8>((s.e ? 1u : 0u) | (snesCpuM16(s) ? 2u : 0u) | (snesCpuX16(s) ? 4u : 0u));
    }
    static u64 keyFor(u32 addr, u8 widthBits) {
        return static_cast<u64>(addr) | (static_cast<u64>(widthBits) << 32);
    }

    SnesCompiledBlock* find(u32 addr, u8 widthBits);
    SnesCompiledBlock* compile(u32 addr, u8 widthBits, std::string* error = nullptr);
    // Used by cache loading (code already allocated/copied by the caller).
    void put(SnesCompiledBlock block);

    // Runs blocks until `state.cycles >= targetCycles` or the CPU waits/stops.
    void run(u32 targetCycles);
    bool executeOneBlock();

    const std::unordered_map<u64, std::unique_ptr<SnesCompiledBlock>>& blocks() const { return blocks_; }
    SnesJitStats& stats() { return stats_; }
    const SnesJitStats& stats() const { return stats_; }
    const std::string& lastError() const { return lastError_; }

private:
    SnesBus* bus_ = nullptr;
    SnesCpuState* state_ = nullptr;
    std::unordered_map<u64, std::unique_ptr<SnesCompiledBlock>> blocks_;
    SnesJitStats stats_;
    std::string lastError_;
};

// Native-code entry used by generated blocks (registered in execHelper).
void snesJitExecHelper(SnesCpuState* cpu, u32 packed, u32 operand);

// Persistent cache: snes_cache/<snes-...-sha256>.snc. Validated by platform
// cache key, version, SnesCpuState size, ROM size/hash, entry CRC-32 and
// trailing RET (0xC3).
SnesCacheResult loadSnesCache(SnesJit& jit, const SnesRom& rom, const std::string& path);
bool saveSnesCache(const SnesJit& jit, const SnesBus& bus, const SnesRom& rom,
                   const std::string& path, std::string& error);

} // namespace RetroRecomp::snes
