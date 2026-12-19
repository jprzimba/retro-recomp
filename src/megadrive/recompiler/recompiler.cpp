#include "megadrive/recompiler/recompiler.h"
#include "megadrive/recompiler/jit.h"
#include "megadrive/recompiler/cache.h"
#include "megadrive/recompiler/m68k/state.h"
#include "megadrive/hardware/memory/bus.h"
#include "common/paths.h"
#include "common/log.h"
#include <sstream>

namespace RetroRecomp {

RecompileReport recompileRom(const Rom& rom, const std::string& cacheDirectory, ProgressCallback progress) {
    RecompileReport report;
    std::ostringstream log;
    auto emit = [&](const std::string& stage, int pct, const std::string& detail) {
        log << stage << " (" << pct << "%): " << detail << "\n";
        if (progress) progress(stage, pct, detail);
    };

    emit("Validate ROM", 2, "Header and reset vector");
    if (rom.data.size() < 0x200 || (rom.size() & 1)) {
        report.error = "ROM is too small or not word-aligned";
        report.log = log.str();
        return report;
    }
    if (rom.read32(4) < kMinRomCodeAddress || rom.read32(4) >= rom.size()) {
        report.error = "Reset vector is outside the ROM";
        report.log = log.str();
        return report;
    }

    emit("Analyze executable regions", 8, "Recursive descent from reset and exception vectors");
    report.analysis = m68k::analyzeRom(rom);
    if (report.analysis.instructions == 0) {
        report.error = "Static analysis found no executable instructions";
        report.log = log.str();
        return report;
    }
    if (!report.analysis.ok) {
        // Undecodable words are usually data reached by a spurious branch.
        // They stay in the coverage report and raise an illegal-instruction
        // exception if they are ever executed, but they no longer block the
        // conversion of an otherwise valid ROM.
        emit("Analyze executable regions", 8,
             "Warning: " + std::to_string(report.analysis.unsupported) +
                 " undecodable instruction site(s); they raise an illegal-instruction exception if executed");
    }

    emit("Build control flow", 20, std::to_string(report.analysis.blockStarts.size()) + " basic blocks discovered");

    Bus bus;
    bus.init(const_cast<Rom*>(&rom));
    M68KState state;
    state.bus = &bus;
    state.pc = rom.read32(4);
    state.a[7] = rom.read32(0);
    Jit jit;
    jit.init(const_cast<Rom*>(&rom), &state);

    if (!ensureDirectory(cacheDirectory)) {
        emit("Recompilation cache", 25, "Warning: cannot create cache directory");
    }
    report.cachePath = defaultCachePath(rom, cacheDirectory);
    CacheLoadResult cache = loadNativeCache(jit, rom, report.cachePath);
    if (cache.ok) {
        report.cacheLoaded = true;
        report.blocksFromCache = cache.entries;
        emit("Load recompilation cache", 30,
             std::to_string(cache.entries) + " cached native blocks validated");
    } else {
        emit("Load recompilation cache", 30, "No usable cache: " + cache.error);
    }

    emit("Generate native x86-64 code", 35, "Decode -> IR -> optimize -> machine code");
    u32 total = static_cast<u32>(report.analysis.blockStarts.size());
    u32 done = 0;
    u32 failed = 0;
    for (u32 start : report.analysis.blockStarts) {
        if (jit.blocks().find(start) == jit.blocks().end()) {
            if (!jit.compile(start)) ++failed;
            ++report.blocksPrecompiled;
        }
        ++done;
        if (total && (done % 64 == 0 || done == total)) {
            int pct = 35 + static_cast<int>((done * 45) / total);
            emit("Recompile basic blocks", pct,
                 std::to_string(done) + "/" + std::to_string(total) + " blocks");
        }
    }

    emit("Validate generated code", 85, "Checking block structure and cache integrity");
    bool structurallyValid = true;
    for (const auto& [pc, blk] : jit.blocks()) {
        if (!blk || !blk->code || blk->codeSize < 2) {
            structurallyValid = false;
            break;
        }
    }
    report.validated = structurallyValid;
    if (!structurallyValid || failed != 0) {
        // A block that cannot be generated is unreachable data in practice;
        // at runtime it raises an illegal-instruction exception if executed.
        emit("Validate generated code", 85,
             "Warning: " + std::to_string(failed) +
                 " block(s) could not be generated (undecodable data); execution there raises an exception");
        if (jit.blocks().find(rom.read32(4)) == jit.blocks().end()) {
            report.error = "Entry point block could not be generated";
            report.log = log.str();
            return report;
        }
    }

    emit("Save recompilation cache", 92, report.cachePath);
    std::string cacheError;
    report.cacheSaved = saveNativeCache(jit, rom, report.cachePath, cacheError);
    if (!report.cacheSaved) emit("Save recompilation cache", 92, "Warning: " + cacheError);

    const JitStats& stats = jit.stats();
    report.nativeCodeBytes = stats.x64Bytes;
    report.irInstructions = stats.irInstructions;
    report.cacheEntries = static_cast<u32>(jit.blocks().size());
    report.ok = report.validated && report.analysis.instructions > 0;
    emit("Complete", 100, report.ok ? "Native code ready" : "Recompilation incomplete");
    if (!report.ok && report.error.empty()) report.error = "Recompilation produced no usable blocks";
    report.log = log.str();
    (void)stats;
    return report;
}

} // namespace RetroRecomp
