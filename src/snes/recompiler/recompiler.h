#pragma once
// SNES recompilation workflow: validate -> static analysis -> compile native
// blocks -> save the persistent `.snc` cache. Mirrors the Mega Drive
// `recompileRom` contract.
#include "snes/cpu/analysis.h"
#include "snes/recompiler/jit.h"
#include "snes/rom.h"
#include <functional>
#include <string>

namespace RetroRecomp::snes {

struct SnesRecompileReport {
    bool ok = false;
    std::string error;
    std::string log;
    std::string cachePath;
    bool cacheLoaded = false;
    bool cacheSaved = false;
    u32 blocksPrecompiled = 0;
    u32 blocksFromCache = 0;
    u32 blocksFailed = 0;
    u32 cacheEntries = 0;
    u64 nativeCodeBytes = 0;
    SnesAnalysisResult analysis;
    SnesJitStats stats;
};

using SnesProgressCallback = std::function<void(const std::string& stage, int pct, const std::string& detail)>;

std::string snesDefaultCachePath(const SnesRom& rom, const std::string& cacheDirectory);
SnesRecompileReport snesRecompileRom(const SnesRom& rom, const std::string& cacheDirectory,
                                     SnesProgressCallback progress = {});

} // namespace RetroRecomp::snes
