#include "snes/recompiler/jit.h"
#include "common/crc32.h"
#include "common/paths.h"
#include "common/x64/emitter.h"
#include "snes/cache.h"
#include "snes/cpu/interp.h"
#include <windows.h>
#include <cstddef>
#include <cstring>
#include <fstream>

namespace RetroRecomp::snes {
namespace {

using x64::CC;
using x64::Emitter;
using x64::Reg;
using x64::Size;

constexpr int offPc = static_cast<int>(offsetof(SnesCpuState, pc));
constexpr int offPbr = static_cast<int>(offsetof(SnesCpuState, pbr));
constexpr int offP = static_cast<int>(offsetof(SnesCpuState, p));
constexpr int offCycles = static_cast<int>(offsetof(SnesCpuState, cycles));
constexpr int offTotalCycles = static_cast<int>(offsetof(SnesCpuState, totalCycles));
constexpr int offExecHelper = static_cast<int>(offsetof(SnesCpuState, execHelper));

u32 packInsn(const SnesInsn& in) {
    return static_cast<u32>(static_cast<u8>(in.mnemonic)) |
           (static_cast<u32>(static_cast<u8>(in.mode)) << 8) |
           (static_cast<u32>(in.length) << 16);
}

bool isNativeBranch(SnesMnemonic m) {
    switch (m) {
    case SnesMnemonic::Bpl: case SnesMnemonic::Bmi: case SnesMnemonic::Bvc:
    case SnesMnemonic::Bvs: case SnesMnemonic::Bcc: case SnesMnemonic::Bcs:
    case SnesMnemonic::Bne: case SnesMnemonic::Beq:
    case SnesMnemonic::Bra: case SnesMnemonic::Brl:
        return true;
    default:
        return false;
    }
}

class BlockGen {
public:
    explicit BlockGen(const SnesIrBlock& block) : b_(block) {}

    std::vector<u8> run() {
        e_.pushReg(x64::R15);
        e_.pushReg(x64::R12);
        e_.pushReg(x64::R13);
        e_.subRsp(0x20);
        e_.movRegReg(x64::R15, x64::RCX, Size::Q);

        // Cycle accounting at block entry (same convention as Mega Drive).
        e_.movRegMem(x64::RAX, x64::R15, offCycles, Size::D);
        e_.aluRegImm(0, x64::RAX, b_.cycles, Size::D); // ADD rax, cycles
        e_.movMemReg(x64::R15, offCycles, x64::RAX, Size::D);
        e_.movRegMem(x64::RAX, x64::R15, offTotalCycles, Size::Q);
        e_.aluRegImm(0, x64::RAX, b_.cycles, Size::D); // sign-extended add to 64-bit
        e_.movMemReg(x64::R15, offTotalCycles, x64::RAX, Size::Q);

        for (const SnesIrInsn& item : b_.code) {
            const SnesInsn& in = item.insn;
            const u16 nextPc = static_cast<u16>((item.address & 0xFFFF) + in.length);
            if (isNativeBranch(in.mnemonic)) {
                emitBranch(item, nextPc);
                break;
            }
            if (in.mnemonic == SnesMnemonic::Jmp && in.mode == SnesAddrMode::Absolute) {
                e_.movMemImm(x64::R15, offPc, in.operand & 0xFFFF, Size::W);
                break;
            }
            if (in.mnemonic == SnesMnemonic::Jml && in.mode == SnesAddrMode::AbsoluteLong) {
                e_.movMemImm(x64::R15, offPc, in.operand & 0xFFFF, Size::W);
                e_.movMemImm(x64::R15, offPbr, (in.operand >> 16) & 0xFF, Size::B);
                break;
            }
            emitHelperCall(packInsn(in), in.operand);
            if (snesIrEndsBlock(in)) break;
        }

        e_.addRsp(0x20);
        e_.popReg(x64::R13);
        e_.popReg(x64::R12);
        e_.popReg(x64::R15);
        e_.ret();
        return std::move(e_.code);
    }

private:
    void emitHelperCall(u32 packed, u32 operand) {
        e_.movRegReg(x64::RCX, x64::R15, Size::Q);
        e_.movRegImm32(x64::RDX, packed);
        e_.movRegImm32(x64::R8, operand);
        e_.movRegMem(x64::R11, x64::R15, offExecHelper, Size::Q);
        e_.callReg(x64::R11);
    }

    void emitBranch(const SnesIrInsn& item, u16 nextPc) {
        const SnesInsn& in = item.insn;
        const u16 curPc = static_cast<u16>(item.address & 0xFFFF);
        const u16 target = static_cast<u16>(curPc + in.length + in.displacement);
        if (in.mnemonic == SnesMnemonic::Bra || in.mnemonic == SnesMnemonic::Brl) {
            e_.movMemImm(x64::R15, offPc, target, Size::W);
            return;
        }
        u32 mask = 0;
        CC cc = CC::E; // condition ZF==1 means "not taken flag tested clear"
        switch (in.mnemonic) {
        case SnesMnemonic::Bpl: mask = kCpuFlagN; cc = CC::E; break;
        case SnesMnemonic::Bmi: mask = kCpuFlagN; cc = CC::NE; break;
        case SnesMnemonic::Bvc: mask = kCpuFlagV; cc = CC::E; break;
        case SnesMnemonic::Bvs: mask = kCpuFlagV; cc = CC::NE; break;
        case SnesMnemonic::Bcc: mask = kCpuFlagC; cc = CC::E; break;
        case SnesMnemonic::Bcs: mask = kCpuFlagC; cc = CC::NE; break;
        case SnesMnemonic::Bne: mask = kCpuFlagZ; cc = CC::E; break;
        case SnesMnemonic::Beq: mask = kCpuFlagZ; cc = CC::NE; break;
        default: break;
        }
        e_.movzxRegMem(x64::RAX, x64::R15, offP, Size::B);
        e_.aluRegImm(4, x64::RAX, mask, Size::D); // AND eax, mask
        e_.testRegReg(x64::RAX, x64::RAX, Size::D);
        e_.movRegImm32(x64::RDX, nextPc);
        e_.movRegImm32(x64::R10, target);
        e_.cmovcc(cc, x64::RDX, x64::R10);
        e_.movMemReg(x64::R15, offPc, x64::RDX, Size::W);
    }

    const SnesIrBlock& b_;
    Emitter e_;
};

void* allocCode(const std::vector<u8>& code) {
    void* mem = VirtualAlloc(nullptr, code.size() + 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) return nullptr;
    std::memcpy(mem, code.data(), code.size());
    return mem;
}

void freeCode(void* code) {
    if (code) VirtualFree(code, 0, MEM_RELEASE);
}

} // namespace

void snesJitExecHelper(SnesCpuState* cpu, u32 packed, u32 operand) {
    if (!cpu || !cpu->bus) return;
    SnesInsn insn;
    insn.mnemonic = static_cast<SnesMnemonic>(packed & 0xFF);
    insn.mode = static_cast<SnesAddrMode>((packed >> 8) & 0xFF);
    insn.length = static_cast<u8>((packed >> 16) & 0xFF);
    insn.operand = operand;
    if (insn.mode == SnesAddrMode::Relative8)
        insn.displacement = static_cast<s8>(operand & 0xFF);
    else if (insn.mode == SnesAddrMode::Relative16)
        insn.displacement = static_cast<s16>(operand & 0xFFFF);
    const SnesStepResult r = snesExecuteInsn(*cpu, insn);
    (void)r;
}

SnesJit::SnesJit() = default;
SnesJit::~SnesJit() { reset(); }

void SnesJit::init(SnesBus* bus, SnesCpuState* state) {
    reset();
    bus_ = bus;
    state_ = state;
}

void SnesJit::reset() {
    for (auto& [key, blk] : blocks_) freeCode(blk->code);
    blocks_.clear();
    stats_ = SnesJitStats{};
    lastError_.clear();
}

SnesCompiledBlock* SnesJit::find(u32 addr, u8 widthBits) {
    const u64 key = keyFor(addr, widthBits);
    auto it = blocks_.find(key);
    if (it == blocks_.end()) return nullptr;
    SnesCompiledBlock* blk = it->second.get();
    if (blk->ramCode) {
        // Reject cached code whose WRAM bytes changed since compilation.
        bool matches = bus_ && blk->sourceBytes.size() == blk->guestBytes;
        for (u32 i = 0; matches && i < blk->guestBytes; ++i) {
            const u32 a = (addr & 0xFF0000u) | static_cast<u16>((addr & 0xFFFFu) + i);
            matches = bus_->read(a) == blk->sourceBytes[i];
        }
        if (!matches) {
            freeCode(blk->code);
            blocks_.erase(it);
            return nullptr;
        }
    }
    return blk;
}

SnesCompiledBlock* SnesJit::compile(u32 addr, u8 widthBits, std::string* error) {
    if (!bus_) {
        lastError_ = "JIT has no bus";
        if (error) *error = lastError_;
        return nullptr;
    }
    const u8 pbr = static_cast<u8>((addr >> 16) & 0xFF);
    const u16 pc = static_cast<u16>(addr & 0xFFFF);
    const bool e = (widthBits & 1) != 0;
    const bool m16 = (widthBits & 2) != 0;
    const bool x16 = (widthBits & 4) != 0;
    SnesIrBlock ir;
    std::string buildError;
    if (!buildSnesIrBlock(*bus_, pbr, pc, e, m16, x16, ir, &buildError)) {
        lastError_ = buildError;
        ++stats_.compileFailures;
        if (error) *error = buildError;
        return nullptr;
    }
    BlockGen gen(ir);
    std::vector<u8> code = gen.run();
    void* mem = allocCode(code);
    if (!mem) {
        lastError_ = "VirtualAlloc failed";
        ++stats_.compileFailures;
        if (error) *error = lastError_;
        return nullptr;
    }
    auto blk = std::make_unique<SnesCompiledBlock>();
    blk->start = addr;
    blk->widthBits = widthBits;
    blk->fallthrough = (static_cast<u32>(pbr) << 16) |
                       static_cast<u16>(pc + (ir.code.empty() ? 0 : ir.guestBytes));
    blk->fallsThrough = !ir.endsBlock;
    blk->cycles = ir.cycles;
    blk->guestBytes = ir.guestBytes;
    blk->irInstructions = static_cast<u32>(ir.code.size());
    blk->codeSize = static_cast<u32>(code.size());
    u32 romOffset = 0;
    blk->ramCode = !bus_->romOffset(addr, romOffset);
    if (blk->ramCode) {
        blk->sourceBytes.reserve(ir.guestBytes);
        for (u32 i = 0; i < ir.guestBytes; ++i) {
            const u32 a = (static_cast<u32>(pbr) << 16) | static_cast<u16>(pc + i);
            blk->sourceBytes.push_back(bus_->read(a));
        }
    }
    blk->codeCopy = std::move(code);
    blk->code = mem;
    SnesCompiledBlock* raw = blk.get();
    blocks_[keyFor(addr, widthBits)] = std::move(blk);
    ++stats_.blocksCompiled;
    stats_.nativeBytes += raw->codeSize;
    stats_.guestInstructions += raw->irInstructions;
    return raw;
}

void SnesJit::put(SnesCompiledBlock block) {
    freeCode(block.code);
    block.code = allocCode(block.codeCopy);
    if (!block.code) return;
    // codeCopy is retained for a future cache save after runtime discovery.
    void* mem = block.code;
    auto blk = std::make_unique<SnesCompiledBlock>(std::move(block));
    blk->code = mem;
    SnesCompiledBlock* raw = blk.get();
    blocks_[keyFor(raw->start, raw->widthBits)] = std::move(blk);
    ++stats_.cacheBlocksLoaded;
}

bool SnesJit::executeOneBlock() {
    if (!state_ || !bus_) return false;
    const u32 addr = (static_cast<u32>(state_->pbr) << 16) | state_->pc;
    const u8 widthBits = widthBitsFor(*state_);
    SnesCompiledBlock* blk = find(addr, widthBits);
    if (!blk) {
        blk = compile(addr, widthBits);
        if (!blk) return false;
    }
    state_->execHelper = reinterpret_cast<void*>(&snesJitExecHelper);
    blk->fn()(state_);
    ++stats_.blocksExecuted;
    return true;
}

void SnesJit::run(u32 targetCycles) {
    if (!state_ || !bus_) return;
    state_->execHelper = reinterpret_cast<void*>(&snesJitExecHelper);
    while (!state_->waiting && !state_->stopped && state_->cycles < targetCycles) {
        const u32 addr = (static_cast<u32>(state_->pbr) << 16) | state_->pc;
        const u8 widthBits = widthBitsFor(*state_);
        SnesCompiledBlock* blk = find(addr, widthBits);
        if (!blk) {
            blk = compile(addr, widthBits);
            if (!blk) {
                // Keep the machine alive: surface the failure as a stop.
                state_->stopped = 1;
                return;
            }
        }
        blk->fn()(state_);
        ++stats_.blocksExecuted;
    }
}

// ---------------------------------------------------------------------------
// Persistent cache
// ---------------------------------------------------------------------------
namespace {
constexpr char kCacheMagic[4] = {'S', 'N', 'R', 'C'};
constexpr u32 kMaxCodeSize = 1 << 20;

void writeU32(std::ofstream& f, u32 v) { f.write(reinterpret_cast<const char*>(&v), 4); }
void writeU64(std::ofstream& f, u64 v) { f.write(reinterpret_cast<const char*>(&v), 8); }
bool readU32(std::ifstream& f, u32& v) { return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), 4)); }
bool readU64(std::ifstream& f, u64& v) { return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), 8)); }
} // namespace

SnesCacheResult loadSnesCache(SnesJit& jit, const SnesRom& rom, const std::string& path) {
    SnesCacheResult result;
    std::ifstream f(toWide(path), std::ios::binary);
    if (!f) { result.error = "cache file not found"; return result; }
    char magic[4]{};
    if (!f.read(magic, 4) || std::memcmp(magic, kCacheMagic, 4) != 0) {
        result.error = "invalid cache magic";
        return result;
    }
    u32 version = 0, stateSize = 0;
    u64 romSize = 0;
    if (!readU32(f, version) || !readU32(f, stateSize) || !readU64(f, romSize)) {
        result.error = "truncated cache header";
        return result;
    }
    if (version != kSnesCacheVersion) { result.error = "cache version mismatch"; return result; }
    if (stateSize != sizeof(SnesCpuState)) { result.error = "CPU state layout mismatch"; return result; }
    if (romSize != rom.size()) { result.error = "ROM size mismatch"; return result; }
    char hash[65]{};
    if (!f.read(hash, 64)) { result.error = "truncated ROM hash"; return result; }
    hash[64] = '\0';
    if (rom.sha256 != hash) { result.error = "ROM hash mismatch"; return result; }
    u32 count = 0;
    if (!readU32(f, count)) { result.error = "truncated cache header"; return result; }
    if (count > 200000) { result.error = "implausible cache entry count"; return result; }

    std::vector<SnesCompiledBlock> loaded;
    loaded.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        u32 start = 0, widthBits = 0, cycles = 0, guestBytes = 0, irCount = 0, codeSize = 0, crc = 0;
        if (!readU32(f, start) || !readU32(f, widthBits) || !readU32(f, cycles) ||
            !readU32(f, guestBytes) || !readU32(f, irCount) || !readU32(f, codeSize) ||
            !readU32(f, crc)) {
            result.error = "truncated cache entry";
            return result;
        }
        if (codeSize == 0 || codeSize > kMaxCodeSize || widthBits > 7) {
            result.error = "invalid cache entry";
            return result;
        }
        std::vector<u8> code(codeSize);
        if (!f.read(reinterpret_cast<char*>(code.data()), codeSize)) {
            result.error = "truncated native code";
            return result;
        }
        if (crc32(code.data(), code.size()) != crc) {
            result.error = "native code CRC mismatch";
            return result;
        }
        if (code.back() != 0xC3) {
            result.error = "native code failed structural validation";
            return result;
        }
        SnesCompiledBlock b;
        b.start = start;
        b.widthBits = static_cast<u8>(widthBits);
        b.fallthrough = start;
        b.fallsThrough = true;
        b.cycles = cycles;
        b.guestBytes = guestBytes;
        b.irInstructions = irCount;
        b.codeSize = codeSize;
        b.codeCopy = std::move(code);
        loaded.push_back(std::move(b));
    }
    for (auto& b : loaded) jit.put(std::move(b));
    result.ok = true;
    result.entries = count;
    return result;
}

bool saveSnesCache(const SnesJit& jit, const SnesBus& bus, const SnesRom& rom,
                   const std::string& path, std::string& error) {
    std::ofstream f(toWide(path), std::ios::binary | std::ios::trunc);
    if (!f) { error = "cannot open cache file for writing"; return false; }
    f.write(kCacheMagic, 4);
    writeU32(f, kSnesCacheVersion);
    writeU32(f, static_cast<u32>(sizeof(SnesCpuState)));
    writeU64(f, rom.size());
    char hash[65]{};
    std::strncpy(hash, rom.sha256.c_str(), 64);
    f.write(hash, 64);
    u32 count = 0;
    for (const auto& [key, blk] : jit.blocks()) {
        if (!blk || !blk->code || !blk->codeSize || blk->ramCode) continue;
        u32 off = 0;
        if (!bus.romOffset(blk->start, off)) continue;
        ++count;
    }
    writeU32(f, count);
    for (const auto& [key, blk] : jit.blocks()) {
        if (!blk || !blk->code || !blk->codeSize || blk->ramCode) continue;
        u32 off = 0;
        if (!bus.romOffset(blk->start, off)) continue;
        writeU32(f, blk->start);
        writeU32(f, blk->widthBits);
        writeU32(f, blk->cycles);
        writeU32(f, blk->guestBytes);
        writeU32(f, blk->irInstructions);
        writeU32(f, blk->codeSize);
        writeU32(f, crc32(blk->code, blk->codeSize));
        f.write(static_cast<const char*>(blk->code), blk->codeSize);
    }
    if (!f) { error = "cache write failed"; return false; }
    return true;
}

} // namespace RetroRecomp::snes
