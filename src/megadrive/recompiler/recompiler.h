#pragma once
#include "megadrive/rom.h"
#include "megadrive/recompiler/m68k/analysis.h"
#include <functional>
#include <string>

namespace RetroRecomp {

struct RecompileReport {
    bool ok = false;
    std::string error;
    m68k::AnalysisResult analysis;
    u32 blocksPrecompiled = 0;
    u32 blocksFromCache = 0;
    u32 cacheEntries = 0;
    u64 nativeCodeBytes = 0;
    u64 irInstructions = 0;
    bool cacheLoaded = false;
    bool cacheSaved = false;
    bool validated = false;
    std::string cachePath;
    std::string log;
};

using ProgressCallback = std::function<void(const std::string& stage, int percent, const std::string& detail)>;

// Analyze a ROM, precompile statically reachable blocks to x64 code, validate
// them and persist the native cache. Runtime-discovered blocks are compiled on
// demand and added to the cache when the game exits.
RecompileReport recompileRom(const Rom& rom, const std::string& cacheDirectory,
                             ProgressCallback progress = {});

} // namespace RetroRecomp
