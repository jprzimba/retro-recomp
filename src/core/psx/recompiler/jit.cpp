#include "core/psx/recompiler/jit.h"
#include "common/crc32.h"
#include "common/paths.h"
#include "common/x64/emitter.h"
#include "core/psx/hardware/bus.h"
#include "core/psx/hardware/map.h"
#include "core/psx/hardware/ram.h"
#include <windows.h>
#include <cstring>
#include <fstream>

namespace RetroRecomp::psx {
	namespace {

		using x64::CC;
		using x64::Emitter;
		using x64::Reg;
		using x64::Size;

		constexpr u32 kMaxBlockInstructions = 12;

		bool instructionEndsBlock(u32 word) {
			const u8 primary = static_cast<u8>(word >> 26);
			if (primary >= 0x01 && primary <= 0x07) {
				return true; // BCONDZ, J/JAL, BEQ..BGTZ
			}
			if (primary == 0x00) {
				const u8 sec = static_cast<u8>(word & 0x3F);
				if (sec == 0x08 || sec == 0x09 || sec == 0x0C || sec == 0x0D) {
					return true; // JR, JALR, SYSCALL, BREAK
				}
			}
			return false;
		}

		bool isCompilableAddress(u32 vaddr) {
			const u32 phys = vaddr & 0x1FFFFFFFu;
			if (phys < memory::RAM_SIZE) {
				return true;
			}
			if (phys >= 0x1FC00000u && phys < 0x1FC00000u + memory::BIOS_SIZE) {
				return true;
			}
			if (phys >= 0x1F800000u && phys < 0x1F800000u + memory::SCRATCHPAD_SIZE) {
				return true;
			}
			if (phys >= 0x1F000000u && phys < 0x1F000000u + memory::EXPANSION_1_SIZE) {
				return true;
			}
			return false;
		}

		class BlockGen {
		public:
			BlockGen(u32 startPc, const std::vector<u32> &words) :
				startPc_(startPc), words_(words) { }

			std::vector<u8> run() {
				e_.pushReg(x64::R15);
				e_.pushReg(x64::R14);
				e_.pushReg(x64::R13);
				e_.pushReg(x64::R12);
				// Windows x64: entry RSP % 16 == 8; four pushes keep 8, so
				// subtract 0x28 (32-byte shadow space + 8 alignment).
				e_.subRsp(0x28);
				e_.movRegReg(x64::R15, x64::RCX, Size::Q);
				e_.movRegReg(x64::R14, x64::RDX, Size::Q);
				e_.movRegReg(x64::R12, x64::R8, Size::D);

				for (size_t i = 0; i < words_.size(); ++i) {
					e_.testRegReg(x64::R12, x64::R12, Size::D);
					e_.jcc(CC::E, epilogue_);
					e_.movRegReg(x64::RCX, x64::R15, Size::Q);
					e_.movRegImm32(x64::RDX, startPc_ + static_cast<u32>(i * 4));
					e_.movRegImm32(x64::R8, words_[i]);
					e_.callReg(x64::R14);
					e_.aluRegImm(5, x64::R12, 1, Size::D); // sub r12d, 1
					e_.testRegReg(x64::RAX, x64::RAX, Size::D);
					e_.jcc(CC::NE, epilogue_);
				}

				e_.bind(epilogue_);
				e_.addRsp(0x28);
				e_.popReg(x64::R12);
				e_.popReg(x64::R13);
				e_.popReg(x64::R14);
				e_.popReg(x64::R15);
				e_.ret();
				return std::move(e_.code);
			}

		private:
			u32 startPc_;
			const std::vector<u32> &words_;
			Emitter e_;
			Emitter::Label epilogue_;
		};

		void* allocCode(const std::vector<u8> &code) {
			void* mem = VirtualAlloc(nullptr, code.size() + 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
			if (!mem) {
				return nullptr;
			}
			std::memcpy(mem, code.data(), code.size());
			return mem;
		}

		void freeCode(void* code) {
			if (code) {
				VirtualFree(code, 0, MEM_RELEASE);
			}
		}

		// Records the RAM pages backing a block so find() can skip source-word
		// comparisons until one of those pages is written.
		void recordBlockPages(PsxCompiledBlock &blk, const memory::Ram &ram) {
			blk.pageCount = 0;
			const u32 phys = blk.startPc & 0x1FFFFFFFu;
			if (phys >= memory::RAM_SIZE || blk.guestBytes == 0) {
				return;
			}
			const u32 end = phys + blk.guestBytes - 1;
			if (end < phys || end >= memory::RAM_SIZE) {
				return;
			}
			const u32 firstPage = phys >> memory::Ram::kPageShift;
			const u32 lastPage = end >> memory::Ram::kPageShift;
			const u32 pages = lastPage - firstPage + 1;
			blk.pageCount = static_cast<u8>(pages > 2 ? 2 : pages);
			for (u32 i = 0; i < blk.pageCount; ++i) {
				blk.pageIndices[i] = firstPage + i;
				blk.pageEpochs[i] = ram.writeEpoch((firstPage + i) * memory::Ram::kPageSize);
			}
		}

	} // namespace

	std::string psxCacheKey(const std::string &discSha256) {
		return std::string("psx-") + kPsxCpuStateLayout + "-" + kPsxHostBackend + "-v" + std::to_string(kPsxCacheVersion) + "-" + discSha256;
	}

	u32 psxJitExecHelper(cpu::Cpu* cpu, u32 expectedPc, u32 instrWord) {
		if (!cpu) {
			return 1;
		}
		return cpu->executeJitInstruction(expectedPc, instrWord) ? 1u : 0u;
	}

	PsxJit::PsxJit() = default;
	PsxJit::~PsxJit() {
		reset();
	}

	void PsxJit::init(cpu::Cpu* cpu) {
		reset();
		cpu_ = cpu;
	}

	void PsxJit::reset() {
		for (auto &[pc, blk] : blocks_) {
			freeCode(blk->code);
		}
		blocks_.clear();
		stats_ = PsxJitStats {};
		lastError_.clear();
	}

	PsxCompiledBlock* PsxJit::find(u32 pc) {
		auto it = blocks_.find(pc);
		if (it == blocks_.end()) {
			return nullptr;
		}
		PsxCompiledBlock* blk = it->second.get();
		if (!cpu_) {
			return blk;
		}
		// Only re-read source words when a backing RAM page was written since
		// the block was compiled/validated.
		if (blk->pageCount > 0) {
			bool pageChanged = false;
			const auto &ram = cpu_->bus().m_ram;
			for (u32 i = 0; i < blk->pageCount; ++i) {
				if (ram.writeEpoch(blk->pageIndices[i] * memory::Ram::kPageSize) != blk->pageEpochs[i]) {
					pageChanged = true;
					break;
				}
			}
			if (pageChanged) {
				const auto &bus = cpu_->bus();
				bool matches = true;
				for (size_t i = 0; i < blk->sourceWords.size(); ++i) {
					if (bus.read32(pc + static_cast<u32>(i * 4)) != blk->sourceWords[i]) {
						matches = false;
						break;
					}
				}
				if (!matches) {
					freeCode(blk->code);
					blocks_.erase(it);
					return nullptr;
				}
				for (u32 i = 0; i < blk->pageCount; ++i) {
					blk->pageEpochs[i] = ram.writeEpoch(blk->pageIndices[i] * memory::Ram::kPageSize);
				}
			}
		}
		return blk;
	}

	PsxCompiledBlock* PsxJit::compile(u32 pc, std::string* error) {
		if (!cpu_) {
			lastError_ = "JIT has no CPU";
			if (error) {
				*error = lastError_;
			}
			return nullptr;
		}
		if ((pc & 3u) != 0 || !isCompilableAddress(pc)) {
			lastError_ = "PC not in a compilable executable region";
			++stats_.compileFailures;
			if (error) {
				*error = lastError_;
			}
			return nullptr;
		}
		std::vector<u32> words;
		words.reserve(kMaxBlockInstructions);
		bool ended = false;
		for (u32 i = 0; i < kMaxBlockInstructions; ++i) {
			const u32 insnPc = pc + i * 4;
			if (!isCompilableAddress(insnPc)) {
				break;
			}
			const u32 word = cpu_->bus().read32(insnPc);
			words.push_back(word);
			if (instructionEndsBlock(word)) {
				ended = true;
				break;
			}
		}
		if (words.empty()) {
			lastError_ = "no instructions at block start";
			++stats_.compileFailures;
			if (error) {
				*error = lastError_;
			}
			return nullptr;
		}
		BlockGen gen(pc, words);
		std::vector<u8> code = gen.run();
		void* mem = allocCode(code);
		if (!mem) {
			lastError_ = "VirtualAlloc failed";
			++stats_.compileFailures;
			if (error) {
				*error = lastError_;
			}
			return nullptr;
		}
		auto blk = std::make_unique<PsxCompiledBlock>();
		blk->startPc = pc;
		blk->instructionCount = static_cast<u32>(words.size());
		blk->guestBytes = static_cast<u32>(words.size() * 4);
		blk->codeSize = static_cast<u32>(code.size());
		blk->endsWithControlFlow = ended;
		blk->sourceWords = words;
		blk->codeCopy = std::move(code);
		blk->code = mem;
		recordBlockPages(*blk, cpu_->bus().m_ram);
		PsxCompiledBlock* raw = blk.get();
		blocks_[pc] = std::move(blk);
		++stats_.blocksCompiled;
		stats_.nativeBytes += raw->codeSize;
		return raw;
	}

	void PsxJit::put(PsxCompiledBlock block) {
		freeCode(block.code);
		block.code = allocCode(block.codeCopy);
		if (!block.code) {
			return;
		}
		auto blk = std::make_unique<PsxCompiledBlock>(std::move(block));
		PsxCompiledBlock* raw = blk.get();
		raw->codeSize = static_cast<u32>(raw->codeCopy.size());
		if (cpu_) {
			recordBlockPages(*raw, cpu_->bus().m_ram);
		}
		blocks_[raw->startPc] = std::move(blk);
		++stats_.cacheBlocksLoaded;
	}

	bool PsxJit::executeOneBlock(u32 maxInstructions) {
		if (!cpu_ || maxInstructions == 0) {
			return false;
		}
		const u32 pc = cpu_->pc();
		PsxCompiledBlock* blk = find(pc);
		if (!blk) {
			blk = compile(pc);
		}
		if (!blk) {
			return false;
		}
		const u64 before = cpu_->jitInstructionCount();
		blk->fn()(cpu_, reinterpret_cast<void*>(&psxJitExecHelper), maxInstructions);
		const u32 executed = static_cast<u32>(cpu_->jitInstructionCount() - before);
		stats_.guestInstructions += executed;
		++stats_.blocksExecuted;
		return executed > 0;
	}

	void PsxJit::run(u32 instructions) {
		if (!cpu_) {
			return;
		}
		u32 remaining = instructions;
		while (remaining > 0) {
			const u32 pc = cpu_->pc();
			PsxCompiledBlock* blk = find(pc);
			if (!blk) {
				blk = compile(pc);
			}
			if (!blk) {
				// Unsupported code region: execute a single instruction via the
				// semantic helper so the machine makes forward progress instead
				// of deadlocking. This is recorded in compileFailures.
				const u32 word = cpu_->bus().read32(pc);
				const u64 before = cpu_->jitInstructionCount();
				cpu_->executeJitInstruction(pc, word);
				const u32 executed = static_cast<u32>(cpu_->jitInstructionCount() - before);
				remaining = executed >= remaining ? 0 : remaining - executed;
				continue;
			}
			const u64 before = cpu_->jitInstructionCount();
			blk->fn()(cpu_, reinterpret_cast<void*>(&psxJitExecHelper), remaining);
			const u32 executed = static_cast<u32>(cpu_->jitInstructionCount() - before);
			++stats_.blocksExecuted;
			stats_.guestInstructions += executed;
			if (executed == 0) {
				break;
			}
			remaining = executed >= remaining ? 0 : remaining - executed;
		}
	}

	// ---------------------------------------------------------------------------
	// Persistent cache
	// ---------------------------------------------------------------------------
	namespace {
		constexpr char kCacheMagic[4] = { 'P', 'S', 'X', 'J' };
		constexpr u32 kMaxCodeSize = 1 << 20;

		void writeU32(std::ofstream &f, u32 v) {
			f.write(reinterpret_cast<const char*>(&v), 4);
		}
		void writeU64(std::ofstream &f, u64 v) {
			f.write(reinterpret_cast<const char*>(&v), 8);
		}
		bool readU32(std::ifstream &f, u32 &v) {
			return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), 4));
		}
		bool readU64(std::ifstream &f, u64 &v) {
			return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), 8));
		}
	} // namespace

	PsxCacheResult loadPsxCache(PsxJit &jit, const PsxDisc &disc, const std::string &path) {
		PsxCacheResult result;
		std::ifstream f(toWide(path), std::ios::binary);
		if (!f) {
			result.error = "cache file not found";
			return result;
		}
		char magic[4] {};
		if (!f.read(magic, 4) || std::memcmp(magic, kCacheMagic, 4) != 0) {
			result.error = "invalid cache magic";
			return result;
		}
		u32 version = 0, layoutHash = 0, backendHash = 0;
		u64 discSize = 0;
		if (!readU32(f, version) || !readU32(f, layoutHash) || !readU32(f, backendHash) || !readU64(f, discSize)) {
			result.error = "truncated cache header";
			return result;
		}
		if (version != kPsxCacheVersion) {
			result.error = "cache version mismatch";
			return result;
		}
		if (layoutHash != crc32(kPsxCpuStateLayout, std::strlen(kPsxCpuStateLayout)) || backendHash != crc32(kPsxHostBackend, std::strlen(kPsxHostBackend))) {
			result.error = "CPU state/backend layout mismatch";
			return result;
		}
		if (discSize != disc.info.fileSize) {
			result.error = "disc size mismatch";
			return result;
		}
		char hash[65] {};
		if (!f.read(hash, 64)) {
			result.error = "truncated disc hash";
			return result;
		}
		hash[64] = '\0';
		if (disc.sha256 != hash) {
			result.error = "disc hash mismatch";
			return result;
		}
		u32 count = 0;
		if (!readU32(f, count)) {
			result.error = "truncated cache header";
			return result;
		}
		if (count > 200000) {
			result.error = "implausible cache entry count";
			return result;
		}

		std::vector<PsxCompiledBlock> loaded;
		loaded.reserve(count);
		for (u32 i = 0; i < count; ++i) {
			u32 startPc = 0, instructionCount = 0, guestBytes = 0, codeSize = 0, crc = 0, endedFlag = 0;
			if (!readU32(f, startPc) || !readU32(f, instructionCount) || !readU32(f, guestBytes) || !readU32(f, codeSize) || !readU32(f, crc) || !readU32(f, endedFlag)) {
				result.error = "truncated cache entry";
				return result;
			}
			if (codeSize == 0 || codeSize > kMaxCodeSize || instructionCount == 0 || instructionCount > 64 || guestBytes != instructionCount * 4) {
				result.error = "invalid cache entry header";
				return result;
			}
			PsxCompiledBlock b;
			b.startPc = startPc;
			b.instructionCount = instructionCount;
			b.guestBytes = guestBytes;
			b.codeSize = codeSize;
			b.endsWithControlFlow = endedFlag != 0;
			b.sourceWords.resize(instructionCount);
			for (u32 w = 0; w < instructionCount; ++w) {
				if (!readU32(f, b.sourceWords[w])) {
					result.error = "truncated cache source words";
					return result;
				}
			}
			b.codeCopy.resize(codeSize);
			if (!f.read(reinterpret_cast<char*>(b.codeCopy.data()), codeSize)) {
				result.error = "truncated native code";
				return result;
			}
			if (crc32(b.codeCopy.data(), b.codeCopy.size()) != crc) {
				result.error = "native code CRC mismatch";
				return result;
			}
			if (b.codeCopy.back() != 0xC3) {
				result.error = "native code failed structural validation";
				return result;
			}
			loaded.push_back(std::move(b));
		}
		for (auto &b : loaded) {
			jit.put(std::move(b));
		}
		result.ok = true;
		result.entries = static_cast<u32>(loaded.size());
		return result;
	}

	bool savePsxCache(const PsxJit &jit, const PsxDisc &disc, const std::string &path, std::string &error) {
		std::ofstream f(toWide(path), std::ios::binary | std::ios::trunc);
		if (!f) {
			error = "cannot open cache file for writing";
			return false;
		}
		f.write(kCacheMagic, 4);
		writeU32(f, kPsxCacheVersion);
		writeU32(f, crc32(kPsxCpuStateLayout, std::strlen(kPsxCpuStateLayout)));
		writeU32(f, crc32(kPsxHostBackend, std::strlen(kPsxHostBackend)));
		writeU64(f, disc.info.fileSize);
		char hash[65] {};
		std::strncpy(hash, disc.sha256.c_str(), 64);
		f.write(hash, 64);
		u32 count = 0;
		for (const auto &[pc, blk] : jit.blocks()) {
			if (blk && blk->code && blk->codeSize && blk->sourceWords.size() == blk->instructionCount) {
				++count;
			}
		}
		writeU32(f, count);
		for (const auto &[pc, blk] : jit.blocks()) {
			if (!blk || !blk->code || !blk->codeSize || blk->sourceWords.size() != blk->instructionCount) {
				continue;
			}
			writeU32(f, blk->startPc);
			writeU32(f, blk->instructionCount);
			writeU32(f, blk->guestBytes);
			writeU32(f, blk->codeSize);
			writeU32(f, crc32(blk->codeCopy.data(), blk->codeCopy.size()));
			writeU32(f, blk->endsWithControlFlow ? 1u : 0u);
			for (u32 word : blk->sourceWords) {
				writeU32(f, word);
			}
			f.write(reinterpret_cast<const char*>(blk->codeCopy.data()), blk->codeSize);
		}
		if (!f) {
			error = "cache write failed";
			return false;
		}
		return true;
	}

} // namespace RetroRecomp::psx
