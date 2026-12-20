#include "core/snes/recompiler/recompiler.h"
#include "common/paths.h"
#include "core/snes/cache.h"
#include <algorithm>
#include <sstream>

namespace RetroRecomp::snes {

	std::string snesDefaultCachePath(const SnesRom &rom, const std::string &cacheDirectory) {
		std::string sha = rom.sha256.empty() ? std::string(64, '0') : rom.sha256;
		return joinPath(cacheDirectory, snesCacheKey(sha, "cpu65c816-v1", "x64") + kSnesCacheExtension);
	}

	SnesRecompileReport snesRecompileRom(const SnesRom &rom, const std::string &cacheDirectory, SnesProgressCallback progress) {
		SnesRecompileReport report;
		std::ostringstream log;
		auto emit = [&](const std::string &stage, int pct, const std::string &detail) {
			log << stage << " (" << pct << "%): " << detail << "\n";
			if (progress) {
				progress(stage, pct, detail);
			}
		};

		emit("Validate ROM", 2, "SNES container and reset vector");
		if (!rom.info.valid) {
			report.error = "invalid SNES ROM container: " + rom.info.validationMessage;
			report.log = log.str();
			return report;
		}
		SnesBus bus;
		if (!bus.load(rom)) {
			report.error = "cannot map ROM image (unsupported map mode)";
			report.log = log.str();
			return report;
		}

		emit("Analyze executable regions", 8, "Recursive descent from reset and exception vectors");
		report.analysis = analyzeSnesRom(bus);
		if (report.analysis.instructions == 0) {
			report.error = "Static analysis found no executable 65C816 instructions";
			report.log = log.str();
			return report;
		}
		if (!report.analysis.complete) {
			emit("Analyze executable regions", 8, "Warning: " + std::to_string(report.analysis.issues.size()) + " analysis issue(s); runtime JIT discovery covers unreached code");
		}

		SnesCpuState state;
		SnesJit jit;
		jit.init(&bus, &state);

		if (!ensureDirectory(cacheDirectory)) {
			emit("Recompilation cache", 25, "Warning: cannot create cache directory");
		}
		report.cachePath = snesDefaultCachePath(rom, cacheDirectory);
		const SnesCacheResult cache = loadSnesCache(jit, rom, report.cachePath);
		if (cache.ok) {
			report.cacheLoaded = true;
			report.blocksFromCache = cache.entries;
			emit("Load recompilation cache", 30, std::to_string(cache.entries) + " cached native blocks validated");
		} else {
			emit("Load recompilation cache", 30, "No usable cache: " + cache.error);
		}

		emit("Generate native x86-64 code", 35, "Decode -> SNES IR -> machine code");
		// Analysis entries do not carry a width state; precompile the two 8-bit
		// entry variants (native and emulation). 16-bit (REP #$30) variants and
		// dynamically reached blocks are compiled lazily by the runtime JIT and
		// saved back into the cache when the game closes.
		std::vector<u32> entries = report.analysis.entries;
		std::sort(entries.begin(), entries.end());
		entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
		const u32 total = static_cast<u32>(entries.size());
		u32 done = 0;
		for (u32 addr : entries) {
			// S-DD1 remaps $20-$3F/$A0-$BF/$C0-$FF at runtime; precompiling
			// those banks from reset-time mapping would install stale native
			// blocks (Street Fighter Alpha 2 executes from $C0 mapped through
			// the S-DD1 MMC after boot). Let the runtime JIT compile them on
			// demand under the live mapping; cache only stable banks.
			const bool cacheable = !rom.info.sdd1 || snesSdd1StableRomAddress(addr);
			for (u8 widthBits : { static_cast<u8>(0), static_cast<u8>(1) }) {
				if (!cacheable || jit.find(addr, widthBits)) {
					continue;
				}
				std::string err;
				if (jit.compile(addr, widthBits, &err)) {
					++report.blocksPrecompiled;
				} else {
					++report.blocksFailed;
				}
			}
			++done;
			if (total && (done % 32 == 0 || done == total)) {
				const int pct = 35 + static_cast<int>((done * 45) / total);
				emit("Recompile basic blocks", pct, std::to_string(done) + "/" + std::to_string(total) + " blocks");
			}
		}

		emit("Validate generated code", 85, "Checking block structure and cache integrity");
		bool structurallyValid = !jit.blocks().empty();
		for (const auto &[key, blk] : jit.blocks()) {
			if (!blk || !blk->code || blk->codeSize < 2) {
				structurallyValid = false;
				break;
			}
		}
		if (!structurallyValid) {
			report.error = "No native blocks could be generated";
			report.log = log.str();
			return report;
		}

		emit("Save recompilation cache", 92, report.cachePath);
		std::string cacheError;
		report.cacheSaved = saveSnesCache(jit, bus, rom, report.cachePath, cacheError);
		if (!report.cacheSaved) {
			emit("Save recompilation cache", 92, "Warning: " + cacheError);
		}

		const SnesJitStats &stats = jit.stats();
		report.nativeCodeBytes = stats.nativeBytes;
		report.cacheEntries = static_cast<u32>(jit.blocks().size());
		report.ok = report.cacheSaved;
		emit("Complete", 100, report.ok ? "Native code ready" : "Recompilation incomplete");
		if (!report.ok && report.error.empty()) {
			report.error = "cache could not be saved";
		}
		report.log = log.str();
		return report;
	}

} // namespace RetroRecomp::snes
