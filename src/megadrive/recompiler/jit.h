#pragma once
#include "megadrive/rom.h"
#include "megadrive/recompiler/ir/ir.h"
#include "megadrive/recompiler/m68k/state.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <deque>
#include <functional>

namespace RetroRecomp {

// Bump when generated code, the M68KState layout, or helper ABI changes.
constexpr u32 kRecompilerCacheVersion = 23;

struct CompiledBlock {
    u32 start = 0;
    u32 fallthrough = 0;
    bool fallsThrough = false;
    u32 cycles = 0;
    u32 guestBytes = 0;
    u32 codeSize = 0;
    u32 irInstructions = 0;
    bool ramCode = false;              // block was compiled from work RAM
    u32 memBase = 0;                   // guest address of ramBytes[0]
    std::vector<u8> ramBytes;          // copy of the guest bytes for SMC checks
    std::vector<u8> codeCopy; // kept only when loaded from/saved to cache
    void* code = nullptr;
    using Fn = void (*)(M68KState*);
    Fn fn() const { return reinterpret_cast<Fn>(code); }
};

struct JitStats {
    u64 blocksCompiled = 0;
    u64 blocksExecuted = 0;
    u64 irInstructions = 0;
    u64 x64Bytes = 0;
    u64 guestInstructions = 0;
    u64 cacheBlocksLoaded = 0;
    u64 cacheBlocksSaved = 0;
    u64 compileFailures = 0;
    u64 illegalOpcodes = 0;
    double lastCompileMs = 0.0;
};

class ExecutableMemory {
public:
    ExecutableMemory() = default;
    ~ExecutableMemory();
    ExecutableMemory(const ExecutableMemory&) = delete;
    ExecutableMemory& operator=(const ExecutableMemory&) = delete;

    void* alloc(size_t bytes, size_t alignment = 16);
    size_t bytesAllocated() const { return allocated_; }
    void reset();

private:
    struct Chunk {
        u8* memory = nullptr;
        size_t size = 0;
        size_t used = 0;
    };
    std::vector<Chunk> chunks_;
    size_t allocated_ = 0;
};

class Jit {
public:
    Jit() = default;
    ~Jit();

    // Native callback invoked when guest execution reaches a hooked address.
    // The callback may inspect/modify the 68k state (registers, memory, PC);
    // changing PC redirects execution before the block at that address runs.
    using HookCallback = std::function<void(M68KState&)>;

    void init(Rom* rom, M68KState* state);
    void reset();
    CompiledBlock* get(u32 pc);
    CompiledBlock* compile(u32 pc);
    void put(CompiledBlock block); // insert an already-generated block (cache)

    // Install/remove a native hook. Hooks are checked at block boundaries, so
    // the address must be a valid instruction boundary (blocks start there
    // naturally when it is a branch target or call entry).
    void setHook(u32 address, HookCallback callback);
    void clearHook(u32 address);
    void clearHooks();
    bool hasHooks() const { return !hooks_.empty(); }

    bool run(u32 targetCycles, int pendingLevel = 0, u32 pendingVector = 0);
    bool executeSingleBlock();

    const std::unordered_map<u32, std::unique_ptr<CompiledBlock>>& blocks() const { return blocks_; }
    JitStats& stats() { return stats_; }
    const JitStats& stats() const { return stats_; }
    const std::string& lastError() const { return lastError_; }
    void setCacheHits(u64 n) { stats_.cacheBlocksLoaded = n; }
    std::function<void(M68KState*)> blockObserver;

private:
    bool selectImage(u32 pc, const u8*& image, size_t& imageSize, u32& memBase, bool& ramCode);
    CompiledBlock* findRamVariant(u32 pc);
    Rom* rom_ = nullptr;
    M68KState* state_ = nullptr;
    std::unordered_map<u32, std::unique_ptr<CompiledBlock>> blocks_;
    std::unordered_map<u32, HookCallback> hooks_;
    // Self-modifying RAM blocks (e.g. an HInt handler that increments its
    // own operand once per scanline) change guest bytes between visits.
    // Stale translations are retained here, keyed by PC and matched by
    // exact guest bytes, so the recurring contents reuse their native
    // code instead of allocating a fresh translation on every line
    // (Contra Hard Corps churned 58k blocks by frame 1800 before this).
    // Executing such a block through the IR interpreter instead would
    // change its cycle accounting relative to neighbouring native
    // blocks (HV-counter reads inside the handler), so variants are
    // always served natively.
    std::unordered_map<u32, std::vector<std::unique_ptr<CompiledBlock>>> ramVariants_;
    int exceptionsLogged_ = 0; // fault-storm guard for the exception log line
    ExecutableMemory exec_;
    JitStats stats_;
    std::string lastError_;
    struct Recent { u32 pc; u32 d0; };
    std::deque<Recent> recentPc_;
};

} // namespace RetroRecomp
