#include "megadrive/recompiler/jit.h"
#include "megadrive/hardware/memory/bus.h"
#include "megadrive/recompiler/ir/ir_builder.h"
#include "megadrive/recompiler/ir/ir_interp.h"
#include "megadrive/recompiler/ir/optimizer.h"
#include "megadrive/recompiler/x64/codegen.h"
#include "common/log.h"
#include <windows.h>
#include <chrono>
#include <cstring>
#include <deque>
#include <cstdio>

namespace RetroRecomp {

ExecutableMemory::~ExecutableMemory() { reset(); }

void ExecutableMemory::reset() {
    for (auto& c : chunks_) {
        if (c.memory) VirtualFree(c.memory, 0, MEM_RELEASE);
    }
    chunks_.clear();
    allocated_ = 0;
}

void* ExecutableMemory::alloc(size_t bytes, size_t alignment) {
    if (alignment < 16) alignment = 16;
    if (!chunks_.empty()) {
        Chunk& c = chunks_.back();
        size_t aligned = (c.used + alignment - 1) & ~(alignment - 1);
        if (aligned + bytes <= c.size) {
            void* p = c.memory + aligned;
            c.used = aligned + bytes;
            allocated_ += bytes;
            return p;
        }
    }
    size_t chunkSize = 64 * 1024;
    if (bytes + alignment > chunkSize) chunkSize = (bytes + alignment + 0xFFFF) & ~size_t(0xFFFF);
    void* mem = VirtualAlloc(nullptr, chunkSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) {
        logError("VirtualAlloc failed for %zu bytes (error %lu)", chunkSize, GetLastError());
        return nullptr;
    }
    Chunk c;
    c.memory = static_cast<u8*>(mem);
    c.size = chunkSize;
    c.used = (bytes + alignment - 1) & ~(alignment - 1);
    chunks_.push_back(c);
    allocated_ += bytes;
    return c.memory;
}

Jit::~Jit() = default;

void Jit::init(Rom* rom, M68KState* state) {
    rom_ = rom;
    state_ = state;
    reset();
}

void Jit::reset() {
    blocks_.clear();
    exec_.reset();
    lastError_.clear();
    recentPc_.clear();
    ramVariants_.clear();
    exceptionsLogged_ = 0;
    stats_ = {};
}

bool Jit::selectImage(u32 pc, const u8*& image, size_t& imageSize, u32& memBase, bool& ramCode) {
    image = nullptr;
    imageSize = 0;
    memBase = 0;
    ramCode = false;
    if (!rom_ || !state_) return false;
    // Mask to the 24-bit bus address first (see machine.cpp): a PC of
    // $FFFFF608 from a vector-table/register jump must select RAM.
    const u32 pc24 = pc & 0xFFFFFFu;
    // Bank-switched ROMs (>4 MiB) execute from the 4 MiB window; PCs
    // are window addresses, never raw file offsets above $400000.
    const size_t romWindow = rom_->size() > 0x400000u ? 0x400000u : rom_->size();
    if (pc24 < romWindow) {
        image = rom_->data.data();
        imageSize = romWindow;
        return true;
    }
    if (state_->bus && pc24 >= 0xE00000u) {
        // The 68000 can execute code placed in work RAM (interrupt trampolines,
        // decompression stubs). Work RAM mirrors every 64 KB, so the low 16
        // bits index it; memBase is the canonical 24-bit mirror base of
        // pc24 (a $FFFFxxxx register form and its $00FFxxxx bus form land
        // on the same bytes).
        image = state_->bus->ram();
        imageSize = state_->bus->ramSize();
        memBase = pc24 & 0xFF0000u;
        ramCode = true;
        return true;
    }
    return false;
}

void Jit::setHook(u32 address, HookCallback callback) {
    if (callback)
        hooks_[address] = std::move(callback);
    else
        hooks_.erase(address);
}

void Jit::clearHook(u32 address) { hooks_.erase(address); }

void Jit::clearHooks() { hooks_.clear(); }

CompiledBlock* Jit::compile(u32 pc) {
    // Canonicalize to the 24-bit bus address (see selectImage): a raw
    // PC such as $04000812 or $FFFFF608 must compile the block the bus
    // would fetch, keyed by that canonical address.
    pc &= 0xFFFFFFu;
    if (!rom_ || !state_) return nullptr;
    const u8* image = nullptr;
    size_t imageSize = 0;
    u32 memBase = 0;
    bool ramCode = false;
    if (!selectImage(pc, image, imageSize, memBase, ramCode)) {
        lastError_ = "code address outside ROM or work RAM";
        ++stats_.compileFailures;
        return nullptr;
    }
    auto start = std::chrono::high_resolution_clock::now();

    ir::BuildResult built = ir::buildBlock(image, imageSize, pc, {}, memBase);
    if (!built.ok) {
        lastError_ = built.error;
        ++stats_.compileFailures;
        return nullptr;
    }
    ir::optimize(built.block);
    x64::GeneratedBlock gen = x64::generate(built.block);
    if (!gen.ok) {
        lastError_ = gen.error;
        ++stats_.compileFailures;
        return nullptr;
    }
    void* mem = exec_.alloc(gen.code.size(), 16);
    if (!mem) {
        lastError_ = "executable memory allocation failed";
        ++stats_.compileFailures;
        return nullptr;
    }
    std::memcpy(mem, gen.code.data(), gen.code.size());
    FlushInstructionCache(GetCurrentProcess(), mem, gen.code.size());

    auto blk = std::make_unique<CompiledBlock>();
    blk->start = pc;
    blk->fallthrough = built.block.fallthrough;
    blk->fallsThrough = built.block.fallsThrough;
    blk->cycles = built.block.cycles;
    blk->guestBytes = built.block.guestBytes;
    blk->codeSize = static_cast<u32>(gen.code.size());
    blk->irInstructions = static_cast<u32>(built.block.code.size());
    blk->code = mem;
    blk->ramCode = ramCode;
    blk->memBase = memBase;
    if (ramCode) {
        const u8* src = image + (pc - memBase);
        blk->ramBytes.assign(src, src + built.block.guestBytes);
    }

    CompiledBlock* raw = blk.get();
    blocks_[pc] = std::move(blk);
    ++stats_.blocksCompiled;
    stats_.irInstructions += raw->irInstructions;
    stats_.x64Bytes += raw->codeSize;
    auto end = std::chrono::high_resolution_clock::now();
    stats_.lastCompileMs = std::chrono::duration<double, std::milli>(end - start).count();
    return raw;
}

CompiledBlock* Jit::findRamVariant(u32 pc) {
    auto vit = ramVariants_.find(pc);
    if (vit == ramVariants_.end() || !state_ || !state_->bus) return nullptr;
    const u8* ram = state_->bus->ram();
    const u32 size = state_->bus->ramSize();
    const u32 off = pc & 0xFFFFu;
    for (auto& variant : vit->second) {
        if (variant->ramBytes.empty()) continue;
        if (off + variant->ramBytes.size() <= size &&
            std::memcmp(ram + off, variant->ramBytes.data(), variant->ramBytes.size()) == 0)
            return variant.get();
    }
    return nullptr;
}

CompiledBlock* Jit::get(u32 pc) {
    pc &= 0xFFFFFFu; // canonical bus address; compile() keys blocks by it
    auto it = blocks_.find(pc);
    if (it != blocks_.end()) {
        CompiledBlock* blk = it->second.get();
        if (blk->ramCode && state_ && state_->bus && !blk->ramBytes.empty()) {
            const u8* ram = state_->bus->ram();
            const u32 size = state_->bus->ramSize();
            const u32 off = pc & 0xFFFFu;
            if (off + blk->ramBytes.size() <= size &&
                std::memcmp(ram + off, blk->ramBytes.data(), blk->ramBytes.size()) != 0) {
                // Self-modifying code: the previous translation is stale.
                // Retain it as a variant (see jit.h) rather than freeing
                // it, so a later visit with the same guest bytes reuses
                // this native code.
                auto& variants = ramVariants_[pc];
                variants.push_back(std::move(it->second));
                blocks_.erase(it);
                if (CompiledBlock* reuse = findRamVariant(pc)) return reuse;
                return compile(pc);
            }
        }
        return blk;
    }
    if (CompiledBlock* reuse = findRamVariant(pc)) return reuse;
    return compile(pc);
}

void Jit::put(CompiledBlock block) {
    if (block.codeSize == 0 || block.codeCopy.size() < block.codeSize) return;
    void* mem = exec_.alloc(block.codeSize, 16);
    if (!mem) return;
    std::memcpy(mem, block.codeCopy.data(), block.codeSize);
    FlushInstructionCache(GetCurrentProcess(), mem, block.codeSize);
    auto blk = std::make_unique<CompiledBlock>(std::move(block));
    blk->code = mem;
    blk->codeCopy.clear();
    blocks_[blk->start] = std::move(blk);
    ++stats_.cacheBlocksLoaded;
}

bool Jit::run(u32 targetCycles, int pendingLevel, u32 pendingVector) {
    if (!state_) return false;
    int safeguard = 0;
    while (state_->cycles < targetCycles) {
        // Deliver a pending interrupt before honouring STOP: the frame
        // loop has already consumed the VDP pending flag when it passes
        // the level in, so returning on `stopped` first would drop the
        // interrupt forever and park the CPU (Super Off Road / Shadow of
        // the Beast / HardBall '95 boot stalls). A request at or below
        // the mask still terminates STOP without being taken, per the
        // 68000 STOP semantics.
        if (pendingLevel > 0) {
            if (m68k_take_interrupt(*state_, pendingLevel, pendingVector)) {
                pendingLevel = 0;
            } else if (state_->stopped) {
                state_->stopped = false;
                pendingLevel = 0;
            }
        }
        if (state_->stopped) return true;
        if (state_->exc != 0) {
            u16 vec = state_->exc;
            state_->exc = 0;
            // Rate-limit globally: a guest faulting in a tight loop (e.g.
            // executing data) would otherwise flood the log file (and the
            // per-line file write) hundreds of thousands of times.
            if (++exceptionsLogged_ <= 32)
                logWarn("CPU exception vector %u at pc=$%06X", vec, state_->pc);
            m68k_take_exception(*state_, vec);
            continue;
        }
        if (pendingLevel > 0) {
            if (m68k_take_interrupt(*state_, pendingLevel, pendingVector)) {
                pendingLevel = 0;
            }
        }
        u32 beforePc = state_->pc;
        u32 beforeCycles = state_->cycles;
        if (!hooks_.empty()) {
            auto hook = hooks_.find(state_->pc);
            if (hook != hooks_.end()) {
                const u32 hookPc = state_->pc;
                hook->second(*state_);
                // The callback may have stopped the CPU, raised an exception or
                // redirected execution; honour that before fetching the block.
                if (state_->stopped) return true;
                if (state_->exc != 0) continue;
                if (state_->pc != hookPc) {
                    beforePc = state_->pc;
                    beforeCycles = state_->cycles;
                }
            }
        }
        CompiledBlock* blk = get(state_->pc);
        if (!blk) {
            ++stats_.illegalOpcodes;
            // Same fault-storm guard as the exception log above: a guest
            // parked on an uncompilable PC would otherwise emit this
            // five-line dump on every retry.
            if (++exceptionsLogged_ <= 32) {
                logWarn("JIT: cannot compile block at $%06X: %s", state_->pc, lastError_.c_str());
                std::string trail;
                for (const auto& p : recentPc_) {
                    char b[32];
                    std::snprintf(b, sizeof b, "%06X:%08X ", p.pc, p.d0);
                    trail += b;
                }
                logWarn("JIT: recent blocks: %s", trail.c_str());
                logWarn("JIT: D0=%08X D1=%08X D2=%08X D3=%08X D4=%08X D5=%08X D6=%08X D7=%08X",
                        state_->d[0], state_->d[1], state_->d[2], state_->d[3],
                        state_->d[4], state_->d[5], state_->d[6], state_->d[7]);
                logWarn("JIT: A0=%08X A1=%08X A2=%08X A3=%08X A4=%08X A5=%08X A6=%08X A7=%08X",
                        state_->a[0], state_->a[1], state_->a[2], state_->a[3],
                        state_->a[4], state_->a[5], state_->a[6], state_->a[7]);
                if (state_->bus) {
                    logWarn("JIT: $FF0040=%04X $FF0042=%02X $FF0043=%02X $FF0044=%08X",
                            state_->bus->read16(0xFF0040), state_->bus->read8(0xFF0042),
                            state_->bus->read8(0xFF0043), state_->bus->read32(0xFF0044));
                }
            }
            state_->pc = beforePc;
            state_->exc = 4;
            if (++safeguard > 1000) return false;
            continue;
        }
        recentPc_.push_back({ beforePc, state_->d[0] });
        if (recentPc_.size() > 32) recentPc_.pop_front();
        ++stats_.blocksExecuted;
        stats_.guestInstructions += blk->irInstructions;
        if (beforePc == 0x3FE2 && Log::instance().debugEnabled()) {
            logDebug("decompress entry A0=%08X A1=%08X A7=%08X ret=%08X",
                     state_->a[0], state_->a[1], state_->a[7],
                     state_->bus ? state_->bus->read32(state_->a[7]) : 0);
        }
        blk->fn()(state_);
        state_->totalCycles += state_->cycles - beforeCycles;
        if (blockObserver) blockObserver(state_);
        if (state_->pc == beforePc && state_->cycles == beforeCycles && !state_->stopped) {
            // A block that neither advanced the clock nor changed PC would
            // loop forever; report rather than hang the host.
            logError("JIT: block at $%06X made no progress", beforePc);
            return false;
        }
        if (++safeguard > 200'000) return false;
    }
    return true;
}

bool Jit::executeSingleBlock() {
    if (!state_) return false;
    if (state_->exc != 0) {
        u16 vec = state_->exc;
        state_->exc = 0;
        m68k_take_exception(*state_, vec);
        return true;
    }
    if (!hooks_.empty()) {
        auto hook = hooks_.find(state_->pc);
        if (hook != hooks_.end()) hook->second(*state_);
        if (state_->stopped) return true;
        if (state_->exc != 0) {
            u16 vec = state_->exc;
            state_->exc = 0;
            m68k_take_exception(*state_, vec);
            return true;
        }
    }
    CompiledBlock* blk = get(state_->pc);
    if (!blk) {
        state_->exc = 4;
        return false;
    }
    const u32 beforeCycles = state_->cycles;
    blk->fn()(state_);
    state_->totalCycles += state_->cycles - beforeCycles;
    return true;
}

} // namespace RetroRecomp
