#include "core/snes/machine.h"
#include "core/snes/apu.h"
#include "core/snes/apu/dsp.h"
#include "core/snes/apu/spc700.h"
#include "core/snes/bus.h"
#include "core/snes/cx4.h"
#include "core/snes/dsp1.h"
#include "core/snes/gsu.h"
#include "core/snes/ppu.h"
#include "core/snes/sdd1.h"
#include "common/crc32.h"
#include "common/paths.h"
#include "common/state_io.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <windows.h>

namespace RetroRecomp::snes {
	namespace {
		constexpr char kSnesStateMagic[8] = { 'R', 'R', 'S', 'N', 'S', 'T', '0', '1' };
		constexpr u32 kSnesStateVersion = 3;
		constexpr size_t kSnesStateHeaderSize = 8 + 4 + 4 + 4 + 64;
		constexpr size_t kSnesStateLimit = 64 * 1024 * 1024;

		std::string stateParentDirectory(const std::string &path) {
			const auto parent = std::filesystem::path(toWide(path)).parent_path();
			return toUtf8(parent.wstring());
		}

		template <typename T>
		void writeVector(StateWriter &w, const std::vector<T> &v) {
			w.pod(static_cast<u32>(v.size()));
			w.raw(v.data(), v.size() * sizeof(T));
		}

		template <typename T>
		bool readVector(StateReader &r, std::vector<T> &v, size_t expectedSize, std::string &error, const char* name) {
			const u32 count = r.pod<u32>();
			if (!r.ok() || count != expectedSize) {
				error = std::string("save-state ") + name + " size mismatch";
				return false;
			}
			v.resize(count);
			if (count > 0) {
				r.raw(v.data(), v.size() * sizeof(T));
			}
			if (!r.ok()) {
				error = std::string("corrupt save-state ") + name;
				return false;
			}
			return true;
		}

	}

	bool SnesMachine::saveStateToMemory(std::vector<u8> &out, std::string &error) const {
		if (!rom_.info.valid || rom_.data.empty()) {
			error = "no SNES ROM loaded";
			return false;
		}
		std::vector<u8> payload;
		payload.reserve(500 * 1024);
		StateWriter w(payload);

		w.pod(frames_);
		w.pod(totalCycles_);
		w.pod(frameApuMainCycles_);
		w.pod(apuCycleAccumulator_);
		w.pod(lastAudioSamples_);
		w.pod(pal_);
		w.pod(applySfa2Patches_);
		w.pod(sfa2PatchesActive_);
		w.pod(superFxEnabled_);
		w.pod(dsp1Enabled_);
		w.pod(nmitimen_);
		w.pod(wrio_);
		w.pod(vblankFlag_);
		w.pod(nmiFlag_);
		w.pod(mpyA_);
		w.pod(mpyB_);
		w.pod(mpyResult_);
		w.pod(dividend_);
		w.pod(divisor_);
		w.pod(quotient_);
		w.pod(remResult_);
		w.raw(htime_, sizeof(htime_));
		w.raw(vtime_, sizeof(vtime_));
		w.pod(timeupFlag_);
		w.pod(hvHasLastEvent_);
		w.pod(hvLastEventCycle_);
		w.pod(hdmaen_);
		w.pod(memsel_);
		w.raw(dmaRegs_, sizeof(dmaRegs_));
		w.pod(wmAddr_);
		w.pod(pad_);
		w.pod(pad2_);
		w.raw(joyRegs_, sizeof(joyRegs_));
		w.raw(serialData_, sizeof(serialData_));
		w.raw(serialIdx_, sizeof(serialIdx_));
		w.pod(serialLatch_);

		// Framebuffer and active display band.
		w.pod(static_cast<u32>(framebuffer_.pixels.size()));
		w.raw(framebuffer_.pixels.data(), framebuffer_.pixels.size() * sizeof(u32));
		w.pod(framebuffer_.activeTop);
		w.pod(framebuffer_.activeBottom);

		// 65C816 CPU state (pointers are rebuilt on load).
		w.pod(cpu_.a);
		w.pod(cpu_.x);
		w.pod(cpu_.y);
		w.pod(cpu_.s);
		w.pod(cpu_.d);
		w.pod(cpu_.pc);
		w.pod(cpu_.pbr);
		w.pod(cpu_.dbr);
		w.pod(cpu_.p);
		w.pod(cpu_.e);
		w.pod(cpu_.waiting);
		w.pod(cpu_.stopped);
		w.pod(cpu_.pad0);
		w.pod(cpu_.cycles);
		w.pod(cpu_.totalCycles);

		// SnesBus memories and mapper state.
		writeVector(w, bus_.wram_);
		writeVector(w, bus_.sram_);
		writeVector(w, bus_.gsuRam_);
		w.pod(bus_.hiRom_);
		w.pod(bus_.exHiRom_);
		w.pod(bus_.fastRom_);
		w.pod(bus_.superFx_);
		w.pod(bus_.superFxGsu2_);
		w.pod(bus_.sdd1Enabled_);

		// S-DD1 coprocessor state.
		{
			const SnesSdd1 &s = bus_.sdd1_;
			w.pod(s.enabled_);
			w.pod(s.r4800_);
			w.pod(s.r4801_);
			w.raw(s.bankRegs_, sizeof(s.bankRegs_));
			for (const auto &dma : s.dma_) {
				w.pod(dma.address);
				w.pod(dma.size);
			}
			w.pod(s.dmaReady_);
			w.pod(s.readCount_);
			w.pod(s.imOffset_);
			w.pod(s.imBitCount_);
			for (const auto &bg : s.bg_) {
				w.pod(bg.codeNumber);
				w.pod(bg.mpsCount);
				w.pod(bg.lpsIndex);
			}
			for (const auto &ctx : s.context_) {
				w.pod(ctx.status);
				w.pod(ctx.mps);
			}
			w.pod(s.bitplanesInfo_);
			w.pod(s.contextBitsInfo_);
			w.raw(s.prevBitplaneBits_, sizeof(s.prevBitplaneBits_));
			w.pod(s.currentBitplane_);
			w.pod(s.bitNumber_);
			w.pod(s.olR0_);
			w.pod(s.olR1_);
			w.pod(s.olR2_);
		}

		// PPU memories and registers.
		{
			const SnesPpu &p = ppu_;
			writeVector(w, p.vram_);
			writeVector(w, p.cgram_);
			writeVector(w, p.oam_);
			w.pod(p.inidisp_);
			w.pod(p.obsel_);
			w.pod(p.oamAddrLow_);
			w.pod(p.oamAddrHigh_);
			w.pod(p.oamAddr_);
			w.pod(p.oamLatch_);
			w.pod(p.bgmode_);
			w.pod(p.mosaic_);
			w.raw(p.bgsc_, sizeof(p.bgsc_));
			w.pod(p.bg12nba_);
			w.pod(p.bg34nba_);
			w.raw(p.scroll_, sizeof(p.scroll_));
			for (const auto &row : p.prevLineScroll_) {
				w.fixed(row);
			}
			w.pod(p.sceneMotionValid_);
			w.pod(p.ofsPrev1_);
			w.pod(p.ofsPrev2_);
			w.pod(p.m7sel_);
			w.raw(p.m7_, sizeof(p.m7_));
			w.pod(p.m7Hofs_);
			w.pod(p.m7Vofs_);
			w.pod(p.m7Prev_);
			w.pod(p.vmain_);
			w.pod(p.vramAddr_);
			w.pod(p.vramReadBuffer_);
			w.pod(p.cgramAddr_);
			w.pod(p.cgramHighLatch_);
			w.pod(p.cgramLatch_);
			w.pod(p.w12sel_);
			w.pod(p.w34sel_);
			w.pod(p.wobjsel_);
			w.raw(p.wh_, sizeof(p.wh_));
			w.pod(p.wbglog_);
			w.pod(p.wobjlog_);
			w.pod(p.tm_);
			w.pod(p.ts_);
			w.pod(p.tmw_);
			w.pod(p.tsw_);
			w.pod(p.cgwsel_);
			w.pod(p.cgadsub_);
			w.pod(p.coldata_);
			w.pod(p.fixedR_);
			w.pod(p.fixedG_);
			w.pod(p.fixedB_);
			w.pod(p.setini_);
			w.pod(p.inVBlank_);
			w.pod(p.pal_);
			w.pod(p.scanline_);
			w.pod(p.hCounter_);
			w.pod(p.vCounter_);
			w.pod(p.counterHigh_);
			w.pod(p.field_);
			w.pod(p.cgramReadHigh_);
			w.pod(p.cgramReadLatch_);
			w.pod(p.mpyResult_);
		}

		// APU: ARAM, SPC700, S-DSP, timers, IPL/resampler and audio options.
		{
			const SnesApu &a = apu_;
			writeVector(w, a.aram_);
			const Spc700 &spc = a.spc_;
			w.pod(spc.pc_);
			w.pod(spc.instrPc_);
			w.pod(spc.a_);
			w.pod(spc.x_);
			w.pod(spc.y_);
			w.pod(spc.sp_);
			w.pod(spc.psw_);
			w.pod(spc.lastOpcode_);
			w.pod(spc.halted_);
			const SnesDsp &dsp = a.dsp_;
			w.raw(dsp.regs_, sizeof(dsp.regs_));
			for (const auto &v : dsp.voices_) {
				w.pod(v);
			}
			w.raw(dsp.envx_, sizeof(dsp.envx_));
			w.raw(dsp.outx_, sizeof(dsp.outx_));
			w.pod(dsp.endx_);
			w.pod(dsp.konPending_);
			w.pod(dsp.dspResetActive_);
			w.pod(dsp.frameCounter_);
			w.pod(dsp.noiseLfsr_);
			w.raw(dsp.echoHistory_, sizeof(dsp.echoHistory_));
			w.pod(dsp.echoHistoryPos_);
			w.pod(dsp.echoOffset_);
			w.pod(dsp.samplesGenerated_);
			w.pod(dsp.musicGain_);
			w.pod(dsp.sfxGain_);
			w.raw(a.hostPort_, sizeof(a.hostPort_));
			w.raw(a.apuPort_, sizeof(a.apuPort_));
			w.raw(a.portWriteSeq_, sizeof(a.portWriteSeq_));
			w.pod(a.dspAddr_);
			w.pod(a.control_);
			w.pod(a.testReg_);
			w.pod(a.aux4_);
			w.pod(a.aux5_);
			for (const auto &timer : a.timers_) {
				w.pod(timer.stage0);
				w.pod(timer.stage1);
				w.pod(timer.stage2);
				w.pod(timer.stage3);
				w.pod(timer.target);
				w.pod(timer.line);
				w.pod(timer.enable);
			}
			w.pod(a.cycleBudget_);
			w.pod(a.dspCycleCounter_);
			w.pod(a.pendingPortIndex_);
			w.pod(a.pendingPortValue_);
			w.pod(static_cast<u8>(a.iplState_));
			w.pod(a.iplActive_);
			w.pod(a.iplDone_);
			w.pod(a.entryPoint_);
			w.pod(a.bytesUploaded_);
			w.pod(a.iplClearIndex_);
			w.pod(a.transferAddr_);
			w.pod(a.transferY_);
			w.pod(a.transferConsumedSeq0_);
			w.pod(a.transferConsumedSeq1_);
			w.pod(a.resamplePrimed_);
			w.pod(a.resamplePhase_);
			w.pod(a.resamplePrevL_);
			w.pod(a.resamplePrevR_);
			w.raw(a.cubicHistory_, sizeof(a.cubicHistory_));
			w.pod(a.cubicCount_);
			w.pod(a.musicVolume_);
			w.pod(a.sfxVolume_);
			w.pod(a.highQualityAudio_);
			w.pod(a.bassBoost_);
			w.pod(a.bassL_);
			w.pod(a.bassR_);
			w.raw(a.outBuffer_, sizeof(a.outBuffer_));
			w.pod(a.outBufferFrames_);
			w.pod(a.audioFrames_);
			w.pod(a.nonZeroAudioFrames_);
			w.pod(a.audioPeak_);
			w.pod(a.audioSumSquares_);
		}

		// GSU / Super FX.
		{
			const SnesGsu &g = gsu_;
			w.fixed(g.regs_);
			w.fixed(g.r_);
			w.pod(g.sfr_);
			w.pod(g.pbr_);
			w.pod(g.rombr_);
			w.pod(g.rambr_);
			w.pod(g.cbr_);
			w.pod(g.pipe_);
			w.pod(g.romBuffer_);
			w.pod(g.lastRamAdr_);
			w.pod(g.color_);
			w.pod(g.plotOption_);
			w.pod(g.sign_);
			w.pod(g.zero_);
			w.pod(g.carry_);
			w.pod(g.overflow_);
			w.pod(g.sreg_);
			w.pod(g.dreg_);
			w.pod(g.cacheActive_);
			w.pod(g.cacheMask_);
			w.pod(g.irqLine_);
			w.pod(g.cycles_);
			w.pod(g.budget_);
			w.pod(g.costCache_);
			w.pod(g.costMem_);
			w.pod(g.costFmult_);
			w.pod(g.costMult_);
			w.pod(g.screenBase_);
			w.pod(g.screenRealHeight_);
			w.pod(g.screenHeight_);
			w.pod(g.screenMode_);
			w.pod(g.screenDirty_);
			w.pod(g.prevScreenMode_);
			w.pod(g.prevScreenHeight_);
			w.fixed(g.screenCol_);
			w.fixed(g.screenX_);
		}

		// DSP-1.
		{
			const SnesDsp1 &d = dsp1_;
			w.pod(d.boundary_);
			w.pod(d.command_);
			w.pod(d.waiting4command_);
			w.pod(d.firstParameter_);
			w.pod(d.inCount_);
			w.pod(d.inIndex_);
			w.pod(d.outCount_);
			w.pod(d.outIndex_);
			w.fixed(d.parameters_);
			w.fixed(d.output_);
			w.pod(d.sinAas_);
			w.pod(d.cosAas_);
			w.pod(d.sinAzs_);
			w.pod(d.cosAzs_);
			w.pod(d.nx_);
			w.pod(d.ny_);
			w.pod(d.nz_);
			w.pod(d.centreX_);
			w.pod(d.centreY_);
			w.pod(d.gx_);
			w.pod(d.gy_);
			w.pod(d.gz_);
			w.pod(d.eLes_);
			w.pod(d.cLes_);
			w.pod(d.gLes_);
			w.pod(d.vPlaneC_);
			w.pod(d.vPlaneE_);
			w.pod(d.vOffset_);
			w.pod(d.secAzsC1_);
			w.pod(d.secAzsE1_);
			w.pod(d.secAzsC2_);
			w.pod(d.secAzsE2_);
			w.pod(d.rasterVs_);
			w.pod(d.rasterAA_);
			w.pod(d.rasterAB_);
			w.pod(d.rasterAC_);
			w.pod(d.rasterAD_);
			w.raw(d.matrixA_, sizeof(d.matrixA_));
			w.raw(d.matrixB_, sizeof(d.matrixB_));
			w.raw(d.matrixC_, sizeof(d.matrixC_));
		}

		// Cx4.
		{
			const SnesCx4 &c = cx4_;
			w.fixed(c.ram_);
			w.pod(c.wfxVal_);
			w.pod(c.wfyVal_);
			w.pod(c.wfzVal_);
			w.pod(c.wfx2Val_);
			w.pod(c.wfy2Val_);
			w.pod(c.wfDist_);
			w.pod(c.wfScale_);
			w.pod(c.fxVal_);
			w.pod(c.fyVal_);
			w.pod(c.angleRes_);
			w.pod(c.fDist_);
			w.pod(c.fDistVal_);
		}

		out.clear();
		out.reserve(kSnesStateHeaderSize + payload.size());
		out.insert(out.end(), kSnesStateMagic, kSnesStateMagic + sizeof(kSnesStateMagic));
		StateWriter header(out);
		header.pod(kSnesStateVersion);
		header.pod(static_cast<u32>(payload.size()));
		header.pod(crc32(payload.data(), payload.size()));
		char sha[64] {};
		std::memcpy(sha, rom_.sha256.data(), std::min<size_t>(rom_.sha256.size(), 64));
		header.raw(sha, sizeof(sha));
		header.raw(payload.data(), payload.size());
		error.clear();
		return true;
	}

	bool SnesMachine::loadStateFromMemory(const u8* data, size_t size, std::string &error) {
		if (!rom_.info.valid || rom_.data.empty()) {
			error = "no SNES ROM loaded";
			return false;
		}
		if (!data || size < kSnesStateHeaderSize) {
			error = "save state is truncated";
			return false;
		}
		StateReader header(data, size);
		char magic[8] {};
		if (!header.raw(magic, sizeof(magic)) || std::memcmp(magic, kSnesStateMagic, sizeof(magic)) != 0) {
			error = "not a Retro Recomp SNES save state";
			return false;
		}
		const u32 version = header.pod<u32>();
		const u32 payloadSize = header.pod<u32>();
		const u32 payloadCrc = header.pod<u32>();
		char sha[64] {};
		header.raw(sha, sizeof(sha));
		if (version != kSnesStateVersion) {
			error = "unsupported SNES save-state version " + std::to_string(version);
			return false;
		}
		if (payloadSize != size - kSnesStateHeaderSize) {
			error = "SNES save-state payload size mismatch";
			return false;
		}
		if (std::memcmp(sha, rom_.sha256.c_str(), std::min<size_t>(rom_.sha256.size(), 64)) != 0) {
			error = "SNES save state belongs to a different ROM";
			return false;
		}
		const u8* payload = data + kSnesStateHeaderSize;
		if (crc32(payload, payloadSize) != payloadCrc) {
			error = "SNES save-state checksum mismatch";
			return false;
		}

		StateReader r(payload, payloadSize);
		const u64 frames = r.pod<u64>();
		const u64 totalCycles = r.pod<u64>();
		const u32 frameApuMainCycles = r.pod<u32>();
		const double apuCycleAccumulator = r.pod<double>();
		const u32 lastAudioSamples = r.pod<u32>();
		const bool pal = r.pod<bool>();
		const bool applySfa2Patches = r.pod<bool>();
		const bool sfa2PatchesActive = r.pod<bool>();
		const bool superFxEnabled = r.pod<bool>();
		const bool dsp1Enabled = r.pod<bool>();
		const u8 nmitimen = r.pod<u8>();
		const u8 wrio = r.pod<u8>();
		const bool vblankFlag = r.pod<bool>();
		const bool nmiFlag = r.pod<bool>();
		const u8 mpyA = r.pod<u8>();
		const u8 mpyB = r.pod<u8>();
		const u16 mpyResult = r.pod<u16>();
		const u16 dividend = r.pod<u16>();
		const u8 divisor = r.pod<u8>();
		const u16 quotient = r.pod<u16>();
		const u16 remResult = r.pod<u16>();
		u8 htime[2] {};
		u8 vtime[2] {};
		r.raw(htime, sizeof(htime));
		r.raw(vtime, sizeof(vtime));
		const bool timeupFlag = r.pod<bool>();
		const bool hvHasLastEvent = r.pod<bool>();
		const u32 hvLastEventCycle = r.pod<u32>();
		const u8 hdmaen = r.pod<u8>();
		const u8 memsel = r.pod<u8>();
		u8 dmaRegs[8][16] {};
		r.raw(dmaRegs, sizeof(dmaRegs));
		const u32 wmAddr = r.pod<u32>();
		const u16 pad = r.pod<u16>();
		const u16 pad2 = r.pod<u16>();
		u8 joyRegs[8] {};
		r.raw(joyRegs, sizeof(joyRegs));
		u16 serialData[2] {};
		r.raw(serialData, sizeof(serialData));
		u8 serialIdx[2] {};
		r.raw(serialIdx, sizeof(serialIdx));
		const bool serialLatch = r.pod<bool>();

		const u32 pixelCount = r.pod<u32>();
		if (!r.ok() || pixelCount != SnesFramebuffer::kWidth * SnesFramebuffer::kHeight) {
			error = "corrupt SNES save-state framebuffer";
			return false;
		}
		std::vector<u32> pixels(pixelCount);
		r.raw(pixels.data(), pixels.size() * sizeof(u32));
		const int activeTop = r.pod<int>();
		const int activeBottom = r.pod<int>();

		SnesCpuState cpu {};
		cpu.a = r.pod<u16>();
		cpu.x = r.pod<u16>();
		cpu.y = r.pod<u16>();
		cpu.s = r.pod<u16>();
		cpu.d = r.pod<u16>();
		cpu.pc = r.pod<u16>();
		cpu.pbr = r.pod<u8>();
		cpu.dbr = r.pod<u8>();
		cpu.p = r.pod<u8>();
		cpu.e = r.pod<u8>();
		cpu.waiting = r.pod<u8>();
		cpu.stopped = r.pod<u8>();
		cpu.pad0 = r.pod<u8>();
		cpu.cycles = r.pod<u32>();
		cpu.totalCycles = r.pod<u64>();

		std::vector<u8> wram;
		std::vector<u8> sram;
		std::vector<u8> gsuRam;
		if (!readVector(r, wram, 128u * 1024u, error, "WRAM") || !readVector(r, sram, bus_.sram_.size(), error, "SRAM") || !readVector(r, gsuRam, bus_.gsuRam_.size(), error, "GSU RAM")) {
			return false;
		}
		const bool hiRom = r.pod<bool>();
		const bool exHiRom = r.pod<bool>();
		const bool fastRom = r.pod<bool>();
		const bool superFx = r.pod<bool>();
		const bool superFxGsu2 = r.pod<bool>();
		const bool sdd1Enabled = r.pod<bool>();

		SnesSdd1 sdd1 {};
		sdd1.enabled_ = r.pod<bool>();
		sdd1.r4800_ = r.pod<u8>();
		sdd1.r4801_ = r.pod<u8>();
		r.raw(sdd1.bankRegs_, sizeof(sdd1.bankRegs_));
		for (auto &dma : sdd1.dma_) {
			dma.address = r.pod<u32>();
			dma.size = r.pod<u16>();
		}
		sdd1.dmaReady_ = r.pod<bool>();
		sdd1.readCount_ = r.pod<u32>();
		sdd1.imOffset_ = r.pod<u32>();
		sdd1.imBitCount_ = r.pod<u8>();
		for (auto &bg : sdd1.bg_) {
			bg.codeNumber = r.pod<u8>();
			bg.mpsCount = r.pod<u8>();
			bg.lpsIndex = r.pod<u8>();
		}
		for (auto &ctx : sdd1.context_) {
			ctx.status = r.pod<u8>();
			ctx.mps = r.pod<u8>();
		}
		sdd1.bitplanesInfo_ = r.pod<u8>();
		sdd1.contextBitsInfo_ = r.pod<u8>();
		r.raw(sdd1.prevBitplaneBits_, sizeof(sdd1.prevBitplaneBits_));
		sdd1.currentBitplane_ = r.pod<u8>();
		sdd1.bitNumber_ = r.pod<u32>();
		sdd1.olR0_ = r.pod<u8>();
		sdd1.olR1_ = r.pod<u8>();
		sdd1.olR2_ = r.pod<u8>();

		std::vector<u8> vram;
		std::vector<u16> cgram;
		std::vector<u8> oam;
		if (!readVector(r, vram, 0x10000, error, "VRAM") || !readVector(r, cgram, 256, error, "CGRAM") || !readVector(r, oam, 544, error, "OAM")) {
			return false;
		}
		SnesPpu ppu {};
		ppu.inidisp_ = r.pod<u8>();
		ppu.obsel_ = r.pod<u8>();
		ppu.oamAddrLow_ = r.pod<u8>();
		ppu.oamAddrHigh_ = r.pod<u8>();
		ppu.oamAddr_ = r.pod<u16>();
		ppu.oamLatch_ = r.pod<u8>();
		ppu.bgmode_ = r.pod<u8>();
		ppu.mosaic_ = r.pod<u8>();
		r.raw(ppu.bgsc_, sizeof(ppu.bgsc_));
		ppu.bg12nba_ = r.pod<u8>();
		ppu.bg34nba_ = r.pod<u8>();
		r.raw(ppu.scroll_, sizeof(ppu.scroll_));
		for (auto &row : ppu.prevLineScroll_) {
			r.fixed(row);
		}
		ppu.sceneMotionValid_ = r.pod<bool>();
		ppu.ofsPrev1_ = r.pod<u8>();
		ppu.ofsPrev2_ = r.pod<u8>();
		ppu.m7sel_ = r.pod<u8>();
		r.raw(ppu.m7_, sizeof(ppu.m7_));
		ppu.m7Hofs_ = r.pod<u16>();
		ppu.m7Vofs_ = r.pod<u16>();
		ppu.m7Prev_ = r.pod<u8>();
		ppu.vmain_ = r.pod<u8>();
		ppu.vramAddr_ = r.pod<u16>();
		ppu.vramReadBuffer_ = r.pod<u16>();
		ppu.cgramAddr_ = r.pod<u8>();
		ppu.cgramHighLatch_ = r.pod<bool>();
		ppu.cgramLatch_ = r.pod<u8>();
		ppu.w12sel_ = r.pod<u8>();
		ppu.w34sel_ = r.pod<u8>();
		ppu.wobjsel_ = r.pod<u8>();
		r.raw(ppu.wh_, sizeof(ppu.wh_));
		ppu.wbglog_ = r.pod<u8>();
		ppu.wobjlog_ = r.pod<u8>();
		ppu.tm_ = r.pod<u8>();
		ppu.ts_ = r.pod<u8>();
		ppu.tmw_ = r.pod<u8>();
		ppu.tsw_ = r.pod<u8>();
		ppu.cgwsel_ = r.pod<u8>();
		ppu.cgadsub_ = r.pod<u8>();
		ppu.coldata_ = r.pod<u8>();
		ppu.fixedR_ = r.pod<u8>();
		ppu.fixedG_ = r.pod<u8>();
		ppu.fixedB_ = r.pod<u8>();
		ppu.setini_ = r.pod<u8>();
		ppu.inVBlank_ = r.pod<bool>();
		ppu.pal_ = r.pod<bool>();
		ppu.scanline_ = r.pod<int>();
		ppu.hCounter_ = r.pod<u16>();
		ppu.vCounter_ = r.pod<u16>();
		ppu.counterHigh_ = r.pod<bool>();
		ppu.field_ = r.pod<bool>();
		ppu.cgramReadHigh_ = r.pod<bool>();
		ppu.cgramReadLatch_ = r.pod<u8>();
		ppu.mpyResult_ = r.pod<u32>();

		// APU.
		std::vector<u8> aram;
		if (!readVector(r, aram, 0x10000, error, "APU ARAM")) {
			return false;
		}
		SnesApu apu {};
		apu.spc_.pc_ = r.pod<u16>();
		apu.spc_.instrPc_ = r.pod<u16>();
		apu.spc_.a_ = r.pod<u8>();
		apu.spc_.x_ = r.pod<u8>();
		apu.spc_.y_ = r.pod<u8>();
		apu.spc_.sp_ = r.pod<u8>();
		apu.spc_.psw_ = r.pod<u8>();
		apu.spc_.lastOpcode_ = r.pod<u8>();
		apu.spc_.halted_ = r.pod<bool>();
		r.raw(apu.dsp_.regs_, sizeof(apu.dsp_.regs_));
		for (auto &v : apu.dsp_.voices_) {
			v = r.pod<SnesDsp::Voice>();
		}
		r.raw(apu.dsp_.envx_, sizeof(apu.dsp_.envx_));
		r.raw(apu.dsp_.outx_, sizeof(apu.dsp_.outx_));
		apu.dsp_.endx_ = r.pod<u8>();
		apu.dsp_.konPending_ = r.pod<u8>();
		apu.dsp_.dspResetActive_ = r.pod<u8>();
		apu.dsp_.frameCounter_ = r.pod<u16>();
		apu.dsp_.noiseLfsr_ = r.pod<u16>();
		r.raw(apu.dsp_.echoHistory_, sizeof(apu.dsp_.echoHistory_));
		apu.dsp_.echoHistoryPos_ = r.pod<int>();
		apu.dsp_.echoOffset_ = r.pod<int>();
		apu.dsp_.samplesGenerated_ = r.pod<u64>();
		apu.dsp_.musicGain_ = r.pod<double>();
		apu.dsp_.sfxGain_ = r.pod<double>();
		r.raw(apu.hostPort_, sizeof(apu.hostPort_));
		r.raw(apu.apuPort_, sizeof(apu.apuPort_));
		r.raw(apu.portWriteSeq_, sizeof(apu.portWriteSeq_));
		apu.dspAddr_ = r.pod<u8>();
		apu.control_ = r.pod<u8>();
		apu.testReg_ = r.pod<u8>();
		apu.aux4_ = r.pod<u8>();
		apu.aux5_ = r.pod<u8>();
		for (auto &timer : apu.timers_) {
			timer.stage0 = r.pod<u32>();
			timer.stage1 = r.pod<bool>();
			timer.stage2 = r.pod<u8>();
			timer.stage3 = r.pod<u8>();
			timer.target = r.pod<u8>();
			timer.line = r.pod<bool>();
			timer.enable = r.pod<bool>();
		}
		apu.cycleBudget_ = r.pod<s64>();
		apu.dspCycleCounter_ = r.pod<u32>();
		apu.pendingPortIndex_ = r.pod<u8>();
		apu.pendingPortValue_ = r.pod<u8>();
		apu.iplState_ = static_cast<SnesApu::IplState>(r.pod<u8>());
		apu.iplActive_ = r.pod<bool>();
		apu.iplDone_ = r.pod<bool>();
		apu.entryPoint_ = r.pod<u16>();
		apu.bytesUploaded_ = r.pod<u32>();
		apu.iplClearIndex_ = r.pod<u8>();
		apu.transferAddr_ = r.pod<u16>();
		apu.transferY_ = r.pod<u8>();
		apu.transferConsumedSeq0_ = r.pod<u32>();
		apu.transferConsumedSeq1_ = r.pod<u32>();
		apu.resamplePrimed_ = r.pod<bool>();
		apu.resamplePhase_ = r.pod<double>();
		apu.resamplePrevL_ = r.pod<s16>();
		apu.resamplePrevR_ = r.pod<s16>();
		r.raw(apu.cubicHistory_, sizeof(apu.cubicHistory_));
		apu.cubicCount_ = r.pod<int>();
		apu.musicVolume_ = r.pod<int>();
		apu.sfxVolume_ = r.pod<int>();
		apu.highQualityAudio_ = r.pod<bool>();
		apu.bassBoost_ = r.pod<bool>();
		apu.bassL_ = r.pod<SnesApu::BassBiquad>();
		apu.bassR_ = r.pod<SnesApu::BassBiquad>();
		r.raw(apu.outBuffer_, sizeof(apu.outBuffer_));
		apu.outBufferFrames_ = r.pod<int>();
		apu.audioFrames_ = r.pod<u64>();
		apu.nonZeroAudioFrames_ = r.pod<u64>();
		apu.audioPeak_ = r.pod<int>();
		apu.audioSumSquares_ = r.pod<double>();

		// GSU.
		SnesGsu gsu {};
		r.fixed(gsu.regs_);
		r.fixed(gsu.r_);
		gsu.sfr_ = r.pod<u32>();
		gsu.pbr_ = r.pod<u32>();
		gsu.rombr_ = r.pod<u32>();
		gsu.rambr_ = r.pod<u32>();
		gsu.cbr_ = r.pod<u32>();
		gsu.pipe_ = r.pod<u32>();
		gsu.romBuffer_ = r.pod<u32>();
		gsu.lastRamAdr_ = r.pod<u32>();
		gsu.color_ = r.pod<u32>();
		gsu.plotOption_ = r.pod<u32>();
		gsu.sign_ = r.pod<u32>();
		gsu.zero_ = r.pod<u32>();
		gsu.carry_ = r.pod<u32>();
		gsu.overflow_ = r.pod<s32>();
		gsu.sreg_ = r.pod<u8>();
		gsu.dreg_ = r.pod<u8>();
		gsu.cacheActive_ = r.pod<bool>();
		gsu.cacheMask_ = r.pod<u32>();
		gsu.irqLine_ = r.pod<bool>();
		gsu.cycles_ = r.pod<u32>();
		gsu.budget_ = r.pod<u32>();
		gsu.costCache_ = r.pod<u32>();
		gsu.costMem_ = r.pod<u32>();
		gsu.costFmult_ = r.pod<u32>();
		gsu.costMult_ = r.pod<u32>();
		gsu.screenBase_ = r.pod<u32>();
		gsu.screenRealHeight_ = r.pod<int>();
		gsu.screenHeight_ = r.pod<int>();
		gsu.screenMode_ = r.pod<int>();
		gsu.screenDirty_ = r.pod<bool>();
		gsu.prevScreenMode_ = r.pod<int>();
		gsu.prevScreenHeight_ = r.pod<int>();
		r.fixed(gsu.screenCol_);
		r.fixed(gsu.screenX_);

		// DSP-1.
		SnesDsp1 dsp1 {};
		dsp1.boundary_ = r.pod<u16>();
		dsp1.command_ = r.pod<u8>();
		dsp1.waiting4command_ = r.pod<bool>();
		dsp1.firstParameter_ = r.pod<bool>();
		dsp1.inCount_ = r.pod<int>();
		dsp1.inIndex_ = r.pod<int>();
		dsp1.outCount_ = r.pod<int>();
		dsp1.outIndex_ = r.pod<int>();
		r.fixed(dsp1.parameters_);
		r.fixed(dsp1.output_);
		dsp1.sinAas_ = r.pod<s16>();
		dsp1.cosAas_ = r.pod<s16>();
		dsp1.sinAzs_ = r.pod<s16>();
		dsp1.cosAzs_ = r.pod<s16>();
		dsp1.nx_ = r.pod<s16>();
		dsp1.ny_ = r.pod<s16>();
		dsp1.nz_ = r.pod<s16>();
		dsp1.centreX_ = r.pod<s16>();
		dsp1.centreY_ = r.pod<s16>();
		dsp1.gx_ = r.pod<s16>();
		dsp1.gy_ = r.pod<s16>();
		dsp1.gz_ = r.pod<s16>();
		dsp1.eLes_ = r.pod<s16>();
		dsp1.cLes_ = r.pod<s16>();
		dsp1.gLes_ = r.pod<s16>();
		dsp1.vPlaneC_ = r.pod<s16>();
		dsp1.vPlaneE_ = r.pod<s16>();
		dsp1.vOffset_ = r.pod<s16>();
		dsp1.secAzsC1_ = r.pod<s16>();
		dsp1.secAzsE1_ = r.pod<s16>();
		dsp1.secAzsC2_ = r.pod<s16>();
		dsp1.secAzsE2_ = r.pod<s16>();
		dsp1.rasterVs_ = r.pod<s16>();
		dsp1.rasterAA_ = r.pod<s16>();
		dsp1.rasterAB_ = r.pod<s16>();
		dsp1.rasterAC_ = r.pod<s16>();
		dsp1.rasterAD_ = r.pod<s16>();
		r.raw(dsp1.matrixA_, sizeof(dsp1.matrixA_));
		r.raw(dsp1.matrixB_, sizeof(dsp1.matrixB_));
		r.raw(dsp1.matrixC_, sizeof(dsp1.matrixC_));

		// Cx4.
		SnesCx4 cx4 {};
		r.fixed(cx4.ram_);
		cx4.wfxVal_ = r.pod<int16_t>();
		cx4.wfyVal_ = r.pod<int16_t>();
		cx4.wfzVal_ = r.pod<int16_t>();
		cx4.wfx2Val_ = r.pod<int16_t>();
		cx4.wfy2Val_ = r.pod<int16_t>();
		cx4.wfDist_ = r.pod<int16_t>();
		cx4.wfScale_ = r.pod<int16_t>();
		cx4.fxVal_ = r.pod<int16_t>();
		cx4.fyVal_ = r.pod<int16_t>();
		cx4.angleRes_ = r.pod<int16_t>();
		cx4.fDist_ = r.pod<int16_t>();
		cx4.fDistVal_ = r.pod<int16_t>();

		if (!r.ok() || r.remaining() != 0) {
			error = "corrupt or truncated SNES save-state payload";
			return false;
		}

		// Commit only after the whole payload validated.
		frames_ = frames;
		totalCycles_ = totalCycles;
		frameApuMainCycles_ = frameApuMainCycles;
		apuCycleAccumulator_ = apuCycleAccumulator;
		lastAudioSamples_ = lastAudioSamples;
		pal_ = pal;
		// Host patch flags describe the current runtime ROM copy, which is not
		// part of the snapshot; keep the current values.
		(void)applySfa2Patches;
		(void)sfa2PatchesActive;
		superFxEnabled_ = superFxEnabled;
		dsp1Enabled_ = dsp1Enabled;
		nmitimen_ = nmitimen;
		wrio_ = wrio;
		vblankFlag_ = vblankFlag;
		nmiFlag_ = nmiFlag;
		mpyA_ = mpyA;
		mpyB_ = mpyB;
		mpyResult_ = mpyResult;
		dividend_ = dividend;
		divisor_ = divisor;
		quotient_ = quotient;
		remResult_ = remResult;
		std::memcpy(htime_, htime, sizeof(htime_));
		std::memcpy(vtime_, vtime, sizeof(vtime_));
		timeupFlag_ = timeupFlag;
		hvHasLastEvent_ = hvHasLastEvent;
		hvLastEventCycle_ = hvLastEventCycle;
		hdmaen_ = hdmaen;
		memsel_ = memsel;
		std::memcpy(dmaRegs_, dmaRegs, sizeof(dmaRegs_));
		wmAddr_ = wmAddr;
		pad_ = pad;
		pad2_ = pad2;
		std::memcpy(joyRegs_, joyRegs, sizeof(joyRegs_));
		std::memcpy(serialData_, serialData, sizeof(serialData_));
		std::memcpy(serialIdx_, serialIdx, sizeof(serialIdx_));
		serialLatch_ = serialLatch;

		framebuffer_.pixels = std::move(pixels);
		framebuffer_.activeTop = activeTop;
		framebuffer_.activeBottom = activeBottom;

		void* const savedExecHelper = cpu_.execHelper;
		cpu_ = cpu;
		cpu_.bus = &bus_;
		cpu_.execHelper = savedExecHelper;

		bus_.wram_ = std::move(wram);
		bus_.sram_ = std::move(sram);
		bus_.sramDirty_ = true;
		bus_.gsuRam_ = std::move(gsuRam);
		bus_.hiRom_ = hiRom;
		bus_.exHiRom_ = exHiRom;
		bus_.fastRom_ = fastRom;
		bus_.superFx_ = superFx;
		bus_.superFxGsu2_ = superFxGsu2;
		bus_.sdd1Enabled_ = sdd1Enabled;
		bus_.sdd1_ = sdd1;
		bus_.sdd1_.rom_ = &bus_.rom_;
		bus_.sdd1_.enabled_ = sdd1Enabled;

		ppu_ = ppu;
		ppu_.vram_ = std::move(vram);
		ppu_.cgram_ = std::move(cgram);
		ppu_.oam_ = std::move(oam);

		apu_ = apu;
		apu_.aram_ = std::move(aram);
		apu_.audioMixer_ = &audioMixer_;
		apu_.spc_.host_ = &apu_;
		apu_.droppedAudioFrames_ = 0;

		gsu_ = gsu;
		gsu_.bus_ = &bus_;
		dsp1_ = dsp1;
		cx4_ = cx4;

		// Per-frame replay buffers are rebuilt at the start of runFrame().
		framePpuWrites_.clear();
		frameDmaWrites_.clear();
		frameMemoryPortWrites_.clear();
		renderVram_.clear();
		visibleEndVram_.clear();
		renderCgram_.clear();
		visibleEndCgram_.clear();
		renderOam_.clear();
		visibleEndOam_.clear();
		audioMixer_.reset();
		error.clear();
		return true;
	}

	bool SnesMachine::saveStateToFile(const std::string &path, std::string &error) const {
		std::vector<u8> bytes;
		if (!saveStateToMemory(bytes, error)) {
			return false;
		}
		const std::string parent = stateParentDirectory(path);
		if (!parent.empty()) {
			std::error_code ec;
			std::filesystem::create_directories(toWide(parent), ec);
		}
		const std::string temp = path + ".tmp";
		std::ofstream out(toWide(temp), std::ios::binary | std::ios::trunc);
		if (!out) {
			error = "cannot create SNES save state: " + path;
			return false;
		}
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		out.flush();
		const bool ok = static_cast<bool>(out);
		out.close();
		if (!ok) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "failed to write SNES save state: " + path;
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "cannot replace SNES save state: " + path;
			return false;
		}
		error.clear();
		return true;
	}

	bool SnesMachine::loadStateFromFile(const std::string &path, std::string &error) {
		std::ifstream in(toWide(path), std::ios::binary | std::ios::ate);
		if (!in) {
			error = "cannot open SNES save state: " + path;
			return false;
		}
		const auto fileSize = in.tellg();
		if (fileSize <= 0 || static_cast<u64>(fileSize) > kSnesStateLimit) {
			error = "SNES save state is empty or too large: " + path;
			return false;
		}
		std::vector<u8> bytes(static_cast<size_t>(fileSize));
		in.seekg(0);
		in.read(reinterpret_cast<char*>(bytes.data()), fileSize);
		if (!in) {
			error = "failed to read SNES save state: " + path;
			return false;
		}
		return loadStateFromMemory(bytes.data(), bytes.size(), error);
	}

} // namespace RetroRecomp::snes
