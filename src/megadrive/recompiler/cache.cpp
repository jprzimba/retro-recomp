#include "megadrive/recompiler/cache.h"
#include "common/crc32.h"
#include "common/paths.h"
#include <fstream>
#include <vector>
#include <cstring>

namespace RetroRecomp {
namespace {
constexpr char kMagic[4] = { 'M', 'D', 'R', 'C' };
constexpr u32 kMaxCodeSize = 1 << 20;

void writeU32(std::ofstream& f, u32 v) { f.write(reinterpret_cast<const char*>(&v), 4); }
void writeU64(std::ofstream& f, u64 v) { f.write(reinterpret_cast<const char*>(&v), 8); }
bool readU32(std::ifstream& f, u32& v) { return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), 4)); }
bool readU64(std::ifstream& f, u64& v) { return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), 8)); }
} // namespace

std::string defaultCachePath(const Rom& rom, const std::string& cacheDirectory) {
    std::string safeHash = rom.sha256;
    if (safeHash.empty()) safeHash = "unknown";
    return joinPath(cacheDirectory, safeHash + ".mdc");
}

CacheLoadResult loadNativeCache(Jit& jit, const Rom& rom, const std::string& path) {
    CacheLoadResult result;
    std::ifstream f(toWide(path), std::ios::binary);
    if (!f) {
        result.error = "cache file not found";
        return result;
    }
    char magic[4]{};
    if (!f.read(magic, 4) || std::memcmp(magic, kMagic, 4) != 0) {
        result.error = "invalid cache magic";
        return result;
    }
    u32 version = 0, stateSize = 0, count = 0;
    u64 romSize = 0;
    if (!readU32(f, version) || !readU32(f, stateSize) || !readU64(f, romSize) || !readU32(f, count)) {
        result.error = "truncated cache header";
        return result;
    }
    if (version != kRecompilerCacheVersion) {
        result.error = "cache version mismatch";
        return result;
    }
    if (stateSize != sizeof(M68KState)) {
        result.error = "CPU state layout mismatch";
        return result;
    }
    if (romSize != rom.size()) {
        result.error = "ROM size mismatch";
        return result;
    }
    char hash[65]{};
    if (!f.read(hash, 64)) {
        result.error = "truncated ROM hash";
        return result;
    }
    hash[64] = '\0';
    if (rom.sha256 != hash) {
        result.error = "ROM hash mismatch";
        return result;
    }
    if (count > 200000) {
        result.error = "implausible cache entry count";
        return result;
    }

    std::vector<CompiledBlock> loaded;
    loaded.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        u32 start = 0, fallthrough = 0, flags = 0, cycles = 0, guestBytes = 0;
        u32 irCount = 0, codeSize = 0, expectedCrc = 0;
        if (!readU32(f, start) || !readU32(f, fallthrough) || !readU32(f, flags) ||
            !readU32(f, cycles) || !readU32(f, guestBytes) || !readU32(f, irCount) ||
            !readU32(f, codeSize) || !readU32(f, expectedCrc)) {
            result.error = "truncated cache entry";
            return result;
        }
        if (codeSize == 0 || codeSize > kMaxCodeSize || start >= rom.size()) {
            result.error = "invalid cache entry";
            return result;
        }
        std::vector<u8> code(codeSize);
        if (!f.read(reinterpret_cast<char*>(code.data()), codeSize)) {
            result.error = "truncated native code";
            return result;
        }
        if (crc32(code.data(), code.size()) != expectedCrc) {
            result.error = "native code CRC mismatch";
            return result;
        }
        // A generated block must end in RET (0xC3). Reject anything else.
        if (code.back() != 0xC3) {
            result.error = "native code failed structural validation";
            return result;
        }
        CompiledBlock b;
        b.start = start;
        b.fallthrough = fallthrough;
        b.fallsThrough = (flags & 1) != 0;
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

bool saveNativeCache(const Jit& jit, const Rom& rom, const std::string& path, std::string& error) {
    std::ofstream f(toWide(path), std::ios::binary | std::ios::trunc);
    if (!f) {
        error = "cannot open cache file for writing";
        return false;
    }
    f.write(kMagic, 4);
    writeU32(f, kRecompilerCacheVersion);
    writeU32(f, static_cast<u32>(sizeof(M68KState)));
    writeU64(f, rom.size());
    u32 count = 0;
    for (const auto& [pc, blk] : jit.blocks()) {
        if (blk && blk->code && blk->codeSize && !blk->ramCode) ++count;
    }
    writeU32(f, count);
    char hash[65]{};
    std::strncpy(hash, rom.sha256.c_str(), 64);
    f.write(hash, 64);
    for (const auto& [pc, blk] : jit.blocks()) {
        if (!blk || !blk->code || !blk->codeSize || blk->ramCode) continue;
        writeU32(f, blk->start);
        writeU32(f, blk->fallthrough);
        writeU32(f, blk->fallsThrough ? 1 : 0);
        writeU32(f, blk->cycles);
        writeU32(f, blk->guestBytes);
        writeU32(f, blk->irInstructions);
        writeU32(f, blk->codeSize);
        u32 crc = crc32(blk->code, blk->codeSize);
        writeU32(f, crc);
        f.write(static_cast<const char*>(blk->code), blk->codeSize);
    }
    if (!f) {
        error = "cache write failed";
        return false;
    }
    return true;
}

} // namespace RetroRecomp
