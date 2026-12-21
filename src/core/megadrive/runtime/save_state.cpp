#include "core/megadrive/runtime/machine.h"
#include "core/megadrive/runtime/state_io.h"
#include "core/megadrive/hardware/memory/bus.h"
#include "core/megadrive/hardware/vdp/vdp.h"
#include "core/megadrive/hardware/z80/z80.h"
#include "core/megadrive/hardware/audio/ym2612.h"
#include "core/megadrive/hardware/audio/psg.h"
#include "core/megadrive/hardware/controllers/controllers.h"
#include "common/crc32.h"
#include "common/paths.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <windows.h>

namespace RetroRecomp {
	namespace {
		constexpr char kStateMagic[8] = { 'R', 'R', 'M', 'D', 'S', 'T', '0', '1' };
		constexpr u32 kStateVersion = 1;
		constexpr size_t kStateHeaderSize = 8 + 4 + 4 + 4 + 64;
		constexpr size_t kStateLimit = 64 * 1024 * 1024;

		std::string stateParentDirectory(const std::string &path) {
			const auto parent = std::filesystem::path(toWide(path)).parent_path();
			return toUtf8(parent.wstring());
		}
	}

	bool Machine::saveStateToMemory(std::vector<u8> &out, std::string &error) const {
		if (!started_) {
			error = "machine is not started";
			return false;
		}
		std::vector<u8> payload;
		payload.reserve(600 * 1024);
		StateWriter w(payload);

		// Machine-level timing/audio state.
		w.pod(frameCount_);
		w.pod(totalCycles_);
		w.pod(audioAccumulator_);
		w.pod(bassBoost_);
		w.pod(bassL_);
		w.pod(bassR_);

		// 68000 architectural state (pointers are rebuilt on load).
		w.raw(state_.d, sizeof(state_.d));
		w.raw(state_.a, sizeof(state_.a));
		w.pod(state_.pc);
		w.pod(state_.usp);
		w.pod(state_.isp);
		w.pod(state_.sr);
		w.pod(state_.flagN);
		w.pod(state_.flagZ);
		w.pod(state_.flagV);
		w.pod(state_.flagC);
		w.pod(state_.flagX);
		w.pod(state_.stopped);
		w.pod(state_.halted);
		w.pod(state_.exc);
		w.pod(state_.cycles);
		w.pod(state_.totalCycles);

		// Framebuffer (immediate visual continuity after loading).
		w.pod(static_cast<u32>(framebuffer_.pixels.size()));
		w.raw(framebuffer_.pixels.data(), framebuffer_.pixels.size() * sizeof(u32));

		// Bus memories and cartridge state.
		w.fixed(bus_.workRam_);
		w.fixed(bus_.z80Ram_);
		w.pod(static_cast<u32>(bus_.sram_.size()));
		w.raw(bus_.sram_.data(), bus_.sram_.size());
		w.pod(bus_.sramStart_);
		w.pod(bus_.sramEnd_);
		w.pod(static_cast<u8>(bus_.sramMode_));
		w.pod(bus_.romBanking_);
		w.fixed(bus_.romBanks_);
		w.pod(bus_.eepromMode_);
		w.pod(static_cast<u8>(bus_.eepromState_));
		w.pod(bus_.eepromPrevSk_);
		w.pod(bus_.eepromPrevDi_);
		w.pod(bus_.eepromCmdShift_);
		w.pod(bus_.eepromCmdBits_);
		w.pod(bus_.eepromAddr_);
		w.pod(bus_.eepromWriteOp_);
		w.pod(bus_.eepromReadyRead_);
		w.pod(bus_.eepromBitPos_);
		w.pod(bus_.eepromSampled_);
		w.pod(bus_.eepromShiftReg_);
		w.pod(bus_.eepromInBits_);
		w.pod(bus_.z80RamWrites_);
		w.pod(bus_.z80BankAddr_);
		w.pod(bus_.z80BusRequested_);
		w.pod(bus_.z80BusGranted_);
		w.pod(bus_.z80ResetReleased_);
		w.pod(bus_.version_);
		w.pod(bus_.z80Accesses_);
		w.fixed(bus_.z80OutPorts_);
		w.fixed(bus_.z80InPorts_);
		w.pod(bus_.ioWrites_);

		// Controller port state (including the 6-button phase timeout).
		for (const auto &port : bus_.pads_.ports_) {
			w.pod(port.buttons);
			w.pod(port.control);
			w.pod(port.th);
			w.pod(port.sixButton);
			w.pod(port.counter);
			w.pod(port.lastTh);
			w.pod(port.thEdgeCycles);
			w.pod(port.thEdgeSeen);
		}

		// VDP state.
		const Vdp &v = bus_.vdp_;
		w.fixed(v.vram_);
		w.fixed(v.cram_);
		w.fixed(v.vsram_);
		w.fixed(v.reg_);
		w.pod(v.address_);
		w.pod(v.code_);
		w.pod(v.controlLatch_);
		w.pod(v.status_);
		w.pod(v.hvLatch_);
		w.pod(v.hvLatched_);
		w.pod(v.pal_);
		w.pod(v.vintPending_);
		w.pod(v.hintPending_);
		w.pod(v.z80VintPending_);
		w.pod(v.line_);
		w.pod(v.hintCounter_);
		w.pod(v.dmaBusy_);
		w.pod(v.dmaBusyUntil_);
		w.pod(v.fillValue_);
		w.pod(v.pendingFill_);
		w.pod(v.pendingFillLen_);
		w.pod(v.pendingFillDest_);
		w.pod(v.pendingFillSourceReg_);
		w.pod(v.pendingFillCode_);
		w.pod(v.frameCount_);
		w.pod(v.dmaTransfers_);
		w.pod(v.dmaBytes_);
		w.pod(v.controlWrites_);
		w.pod(v.dataWrites_);
		w.pod(v.vramWrites_);
		w.pod(v.cramWrites_);
		w.pod(v.dataByteWrites_);
		w.pod(v.dataLatch_);
		w.pod(v.vsramWrites_);
		w.pod(v.registerWrites_);
		w.pod(v.dmaRequests_);
		w.pod(v.dmaRejected_);
		w.pod(v.lastCode_);
		w.fixed(v.prevHscrollA_);
		w.fixed(v.prevHscrollB_);
		w.fixed(v.prevVscrollA_);
		w.fixed(v.prevVscrollB_);
		w.pod(v.sceneMotionValid_);

		// Z80 CPU.
		w.pod(bus_.z80_ != nullptr);
		if (bus_.z80_) {
			const Z80 &z = *bus_.z80_;
			w.pod(z.a_);
			w.pod(z.f_);
			w.pod(z.b_);
			w.pod(z.c_);
			w.pod(z.d_);
			w.pod(z.e_);
			w.pod(z.h_);
			w.pod(z.l_);
			w.pod(z.a2_);
			w.pod(z.f2_);
			w.pod(z.b2_);
			w.pod(z.c2_);
			w.pod(z.d2_);
			w.pod(z.e2_);
			w.pod(z.h2_);
			w.pod(z.l2_);
			w.pod(z.ix_);
			w.pod(z.iy_);
			w.pod(z.sp_);
			w.pod(z.pc_);
			w.pod(z.i_);
			w.pod(z.r_);
			w.pod(z.iff1_);
			w.pod(z.iff2_);
			w.pod(z.im_);
			w.pod(z.halted_);
			w.pod(z.irq_);
			w.pod(z.nmiPending_);
			w.pod(z.cycles_);
			w.pod(z.instructions_);
			w.pod(z.opCycles_);
			w.pod(z.prefix_);
			w.pod(z.ixDisp_);
			w.pod(z.blockRepeat_);
		}

		// YM2612.
		w.pod(bus_.ym_ != nullptr);
		if (bus_.ym_) {
			const Ym2612 &ym = *bus_.ym_;
			w.fixed(ym.reg_);
			w.fixed(ym.address_);
			w.fixed(ym.dacFifo_);
			w.pod(ym.dacCount_);
			w.pod(ym.dacLast_);
			w.pod(ym.dacDc_);
			w.pod(ym.dacWrites_);
			w.pod(ym.writes_);
			w.pod(ym.keyOnWrites_);
			w.fixed(ym.keyOnChannel_);
			w.pod(ym.musicGain_);
			w.pod(ym.sfxGain_);
			for (const auto &c : ym.ch_) {
				w.pod(c);
			}
			for (const auto &o : ym.ops_) {
				w.pod(o);
			}
			w.fixed(ym.channelEnergy_);
			w.fixed(ym.channelSamples_);
			w.fixed(ym.channelPeak_);
			w.fixed(ym.channelPitchChanges_);
			w.pod(ym.dacEnergy_);
			w.pod(ym.dacSamples_);
			w.fixed(ym.regWriteCount_);
			w.pod(ym.status_);
			w.pod(ym.clock_);
			w.pod(ym.sampleRate_);
			w.pod(ym.timerACounter_);
			w.pod(ym.timerBCounter_);
			w.pod(ym.timerAReload_);
			w.pod(ym.timerBReload_);
			w.pod(ym.timerAPeriod_);
			w.pod(ym.timerBPeriod_);
			w.pod(ym.timerMode_);
			w.pod(ym.timerALoad_);
			w.pod(ym.timerBLoad_);
			w.pod(ym.timerAIrq_);
			w.pod(ym.timerBIrq_);
			w.pod(ym.irq_);
			w.pod(ym.sampleCounter_);
			w.pod(ym.genSamples_);
			w.pod(ym.egCounter_);
			w.pod(ym.egAccum_);
			w.pod(ym.timerAccum_);
			w.pod(ym.highQuality_);
			w.pod(ym.phaseDiv_);
			w.fixed(ym.hqCoeffs_);
			w.fixed(ym.hqRingL_);
			w.fixed(ym.hqRingR_);
			w.pod(ym.hqPos_);
			w.pod(ym.hqRate_);
		}

		// PSG.
		w.pod(bus_.psg_ != nullptr);
		if (bus_.psg_) {
			const Psg &psg = *bus_.psg_;
			w.pod(psg.clock_);
			w.pod(psg.sampleRate_);
			for (const auto &tone : psg.tones_) {
				w.pod(tone);
			}
			w.pod(psg.noise_);
			w.pod(psg.noiseControl_);
			w.pod(psg.noiseLfsr_);
			w.pod(psg.noiseCounter_);
			w.pod(psg.latchedChannel_);
			w.pod(psg.isNoise_);
			w.pod(psg.isFreq_);
			w.pod(psg.writes_);
			w.pod(psg.gain_);
		}

		out.clear();
		out.reserve(kStateHeaderSize + payload.size());
		out.insert(out.end(), kStateMagic, kStateMagic + sizeof(kStateMagic));
		StateWriter header(out);
		header.pod(kStateVersion);
		header.pod(static_cast<u32>(payload.size()));
		header.pod(crc32(payload.data(), payload.size()));
		char sha[64] {};
		std::memcpy(sha, rom_.sha256.data(), std::min<size_t>(rom_.sha256.size(), 64));
		header.raw(sha, sizeof(sha));
		header.raw(payload.data(), payload.size());
		error.clear();
		return true;
	}

	bool Machine::loadStateFromMemory(const u8 *data, size_t size, std::string &error) {
		if (!started_) {
			error = "machine is not started";
			return false;
		}
		if (!data || size < kStateHeaderSize) {
			error = "save state is truncated";
			return false;
		}
		StateReader header(data, size);
		char magic[8] {};
		if (!header.raw(magic, sizeof(magic)) || std::memcmp(magic, kStateMagic, sizeof(magic)) != 0) {
			error = "not a Retro Recomp Mega Drive save state";
			return false;
		}
		const u32 version = header.pod<u32>();
		const u32 payloadSize = header.pod<u32>();
		const u32 payloadCrc = header.pod<u32>();
		char sha[64] {};
		header.raw(sha, sizeof(sha));
		if (version != kStateVersion) {
			error = "unsupported save-state version " + std::to_string(version);
			return false;
		}
		if (payloadSize != size - kStateHeaderSize) {
			error = "save-state payload size mismatch";
			return false;
		}
		const char *romSha = rom_.sha256.c_str();
		if (std::memcmp(sha, romSha, std::min<size_t>(rom_.sha256.size(), 64)) != 0) {
			error = "save state belongs to a different ROM";
			return false;
		}
		const u8 *payload = data + kStateHeaderSize;
		if (crc32(payload, payloadSize) != payloadCrc) {
			error = "save-state checksum mismatch";
			return false;
		}

		StateReader r(payload, payloadSize);
		const u64 frameCount = r.pod<u64>();
		const u64 totalCycles = r.pod<u64>();
		const double audioAccumulator = r.pod<double>();
		const bool bassBoost = r.pod<bool>();
		const AudioBiquad bassL = r.pod<AudioBiquad>();
		const AudioBiquad bassR = r.pod<AudioBiquad>();

		M68KState cpu {};
		r.raw(cpu.d, sizeof(cpu.d));
		r.raw(cpu.a, sizeof(cpu.a));
		cpu.pc = r.pod<u32>();
		cpu.usp = r.pod<u32>();
		cpu.isp = r.pod<u32>();
		cpu.sr = r.pod<u16>();
		cpu.flagN = r.pod<u8>();
		cpu.flagZ = r.pod<u8>();
		cpu.flagV = r.pod<u8>();
		cpu.flagC = r.pod<u8>();
		cpu.flagX = r.pod<u8>();
		cpu.stopped = r.pod<u8>();
		cpu.halted = r.pod<u8>();
		cpu.exc = r.pod<u8>();
		cpu.cycles = r.pod<u32>();
		cpu.totalCycles = r.pod<u64>();

		const u32 pixelCount = r.pod<u32>();
		if (!r.ok() || pixelCount != FrameBuffer::Width * FrameBuffer::Height) {
			error = "corrupt save-state framebuffer";
			return false;
		}
		std::vector<u32> pixels(pixelCount);
		r.raw(pixels.data(), pixels.size() * sizeof(u32));
		if (!r.ok()) {
			error = "corrupt save-state framebuffer";
			return false;
		}

		std::array<u8, 0x10000> workRam {};
		std::array<u8, 0x2000> z80Ram {};
		r.fixed(workRam);
		r.fixed(z80Ram);
		const u32 sramSize = r.pod<u32>();
		if (!r.ok() || sramSize > 0x200000u || sramSize != bus_.sram_.size()) {
			error = "save-state SRAM size mismatch";
			return false;
		}
		std::vector<u8> sram(sramSize);
		r.raw(sram.data(), sram.size());

		const u32 sramStart = r.pod<u32>();
		const u32 sramEnd = r.pod<u32>();
		const u8 sramMode = r.pod<u8>();
		const bool romBanking = r.pod<bool>();
		std::array<u8, 8> romBanks {};
		r.fixed(romBanks);
		const bool eepromMode = r.pod<bool>();
		const u8 eepromState = r.pod<u8>();
		const bool eepromPrevSk = r.pod<bool>();
		const bool eepromPrevDi = r.pod<bool>();
		const u32 eepromCmdShift = r.pod<u32>();
		const int eepromCmdBits = r.pod<int>();
		const u32 eepromAddr = r.pod<u32>();
		const bool eepromWriteOp = r.pod<bool>();
		const bool eepromReadyRead = r.pod<bool>();
		const u32 eepromBitPos = r.pod<u32>();
		const bool eepromSampled = r.pod<bool>();
		const u32 eepromShiftReg = r.pod<u32>();
		const int eepromInBits = r.pod<int>();
		const u64 z80RamWrites = r.pod<u64>();
		const u32 z80BankAddr = r.pod<u32>();
		const bool z80BusRequested = r.pod<bool>();
		const bool z80BusGranted = r.pod<bool>();
		const bool z80ResetReleased = r.pod<bool>();
		const u8 busVersion = r.pod<u8>();
		const u64 z80Accesses = r.pod<u64>();
		std::array<u32, 0x100> z80OutPorts {};
		std::array<u32, 0x100> z80InPorts {};
		r.fixed(z80OutPorts);
		r.fixed(z80InPorts);
		const u64 ioWrites = r.pod<u64>();

		std::array<Controllers::Port, 3> padPorts {};
		for (auto &port : padPorts) {
			port.buttons = r.pod<u16>();
			port.control = r.pod<u8>();
			port.th = r.pod<bool>();
			port.sixButton = r.pod<bool>();
			port.counter = r.pod<int>();
			port.lastTh = r.pod<bool>();
			port.thEdgeCycles = r.pod<u64>();
			port.thEdgeSeen = r.pod<bool>();
		}

		std::array<u8, Vdp::kVramSize> vram {};
		std::array<u16, 64> cram {};
		std::array<u16, 64> vsram {};
		std::array<u8, 32> regs {};
		r.fixed(vram);
		r.fixed(cram);
		r.fixed(vsram);
		r.fixed(regs);
		const u16 vdpAddress = r.pod<u16>();
		const u8 vdpCode = r.pod<u8>();
		const bool vdpControlLatch = r.pod<bool>();
		const u16 vdpStatus = r.pod<u16>();
		const u16 vdpHvLatch = r.pod<u16>();
		const bool vdpHvLatched = r.pod<bool>();
		const bool vdpPal = r.pod<bool>();
		const bool vdpVintPending = r.pod<bool>();
		const bool vdpHintPending = r.pod<bool>();
		const bool vdpZ80VintPending = r.pod<bool>();
		const int vdpLine = r.pod<int>();
		const int vdpHintCounter = r.pod<int>();
		const bool vdpDmaBusy = r.pod<bool>();
		const u64 vdpDmaBusyUntil = r.pod<u64>();
		const u8 vdpFillValue = r.pod<u8>();
		const bool vdpPendingFill = r.pod<bool>();
		const u32 vdpPendingFillLen = r.pod<u32>();
		const u32 vdpPendingFillDest = r.pod<u32>();
		const u32 vdpPendingFillSourceReg = r.pod<u32>();
		const u8 vdpPendingFillCode = r.pod<u8>();
		const u32 vdpFrameCount = r.pod<u32>();
		const u32 vdpDmaTransfers = r.pod<u32>();
		const u32 vdpDmaBytes = r.pod<u32>();
		const u32 vdpControlWrites = r.pod<u32>();
		const u32 vdpDataWrites = r.pod<u32>();
		const u32 vdpVramWrites = r.pod<u32>();
		const u32 vdpCramWrites = r.pod<u32>();
		const u32 vdpDataByteWrites = r.pod<u32>();
		const u16 vdpDataLatch = r.pod<u16>();
		const u32 vdpVsramWrites = r.pod<u32>();
		const u32 vdpRegisterWrites = r.pod<u32>();
		const u32 vdpDmaRequests = r.pod<u32>();
		const u32 vdpDmaRejected = r.pod<u32>();
		const u8 vdpLastCode = r.pod<u8>();
		std::array<s16, 224> prevHscrollA {};
		std::array<s16, 224> prevHscrollB {};
		std::array<s16, 224> prevVscrollA {};
		std::array<s16, 224> prevVscrollB {};
		r.fixed(prevHscrollA);
		r.fixed(prevHscrollB);
		r.fixed(prevVscrollA);
		r.fixed(prevVscrollB);
		const bool vdpSceneMotionValid = r.pod<bool>();

		// Z80.
		const bool hasZ80 = r.pod<bool>();
		if (hasZ80 != (bus_.z80_ != nullptr)) {
			error = "save-state Z80 presence mismatch";
			return false;
		}
		Z80 z80State {};
		if (hasZ80) {
			Z80 &z = z80State;
			z.a_ = r.pod<u8>();
			z.f_ = r.pod<u8>();
			z.b_ = r.pod<u8>();
			z.c_ = r.pod<u8>();
			z.d_ = r.pod<u8>();
			z.e_ = r.pod<u8>();
			z.h_ = r.pod<u8>();
			z.l_ = r.pod<u8>();
			z.a2_ = r.pod<u8>();
			z.f2_ = r.pod<u8>();
			z.b2_ = r.pod<u8>();
			z.c2_ = r.pod<u8>();
			z.d2_ = r.pod<u8>();
			z.e2_ = r.pod<u8>();
			z.h2_ = r.pod<u8>();
			z.l2_ = r.pod<u8>();
			z.ix_ = r.pod<u16>();
			z.iy_ = r.pod<u16>();
			z.sp_ = r.pod<u16>();
			z.pc_ = r.pod<u16>();
			z.i_ = r.pod<u8>();
			z.r_ = r.pod<u8>();
			z.iff1_ = r.pod<bool>();
			z.iff2_ = r.pod<bool>();
			z.im_ = r.pod<u8>();
			z.halted_ = r.pod<bool>();
			z.irq_ = r.pod<bool>();
			z.nmiPending_ = r.pod<bool>();
			z.cycles_ = r.pod<u64>();
			z.instructions_ = r.pod<u64>();
			z.opCycles_ = r.pod<int>();
			z.prefix_ = r.pod<u8>();
			z.ixDisp_ = r.pod<u8>();
			z.blockRepeat_ = r.pod<bool>();
		}

		// YM2612.
		const bool hasYm = r.pod<bool>();
		if (hasYm != (bus_.ym_ != nullptr)) {
			error = "save-state YM2612 presence mismatch";
			return false;
		}
		Ym2612 ymState {};
		if (hasYm) {
			Ym2612 &ym = ymState;
			r.fixed(ym.reg_);
			r.fixed(ym.address_);
			r.fixed(ym.dacFifo_);
			ym.dacCount_ = r.pod<u32>();
			ym.dacLast_ = r.pod<u8>();
			ym.dacDc_ = r.pod<double>();
			ym.dacWrites_ = r.pod<unsigned long long>();
			ym.writes_ = r.pod<unsigned long long>();
			ym.keyOnWrites_ = r.pod<unsigned long long>();
			r.fixed(ym.keyOnChannel_);
			ym.musicGain_ = r.pod<int>();
			ym.sfxGain_ = r.pod<int>();
			for (auto &c : ym.ch_) {
				c = r.pod<Ym2612::Channel>();
			}
			for (auto &o : ym.ops_) {
				o = r.pod<Ym2612::Operator>();
			}
			r.fixed(ym.channelEnergy_);
			r.fixed(ym.channelSamples_);
			r.fixed(ym.channelPeak_);
			r.fixed(ym.channelPitchChanges_);
			ym.dacEnergy_ = r.pod<unsigned long long>();
			ym.dacSamples_ = r.pod<unsigned long long>();
			r.fixed(ym.regWriteCount_);
			ym.status_ = r.pod<u8>();
			ym.clock_ = r.pod<u32>();
			ym.sampleRate_ = r.pod<u32>();
			ym.timerACounter_ = r.pod<s32>();
			ym.timerBCounter_ = r.pod<s32>();
			ym.timerAReload_ = r.pod<s32>();
			ym.timerBReload_ = r.pod<s32>();
			ym.timerAPeriod_ = r.pod<u32>();
			ym.timerBPeriod_ = r.pod<u32>();
			ym.timerMode_ = r.pod<u8>();
			ym.timerALoad_ = r.pod<bool>();
			ym.timerBLoad_ = r.pod<bool>();
			ym.timerAIrq_ = r.pod<bool>();
			ym.timerBIrq_ = r.pod<bool>();
			ym.irq_ = r.pod<bool>();
			ym.sampleCounter_ = r.pod<u32>();
			ym.genSamples_ = r.pod<unsigned long long>();
			ym.egCounter_ = r.pod<u32>();
			ym.egAccum_ = r.pod<double>();
			ym.timerAccum_ = r.pod<double>();
			ym.highQuality_ = r.pod<bool>();
			ym.phaseDiv_ = r.pod<u32>();
			r.fixed(ym.hqCoeffs_);
			r.fixed(ym.hqRingL_);
			r.fixed(ym.hqRingR_);
			ym.hqPos_ = r.pod<u32>();
			ym.hqRate_ = r.pod<u32>();
		}

		// PSG.
		const bool hasPsg = r.pod<bool>();
		if (hasPsg != (bus_.psg_ != nullptr)) {
			error = "save-state PSG presence mismatch";
			return false;
		}
		Psg psgState {};
		if (hasPsg) {
			Psg &psg = psgState;
			psg.clock_ = r.pod<u32>();
			psg.sampleRate_ = r.pod<u32>();
			for (auto &tone : psg.tones_) {
				tone = r.pod<Psg::Tone>();
			}
			psg.noise_ = r.pod<Psg::Tone>();
			psg.noiseControl_ = r.pod<u8>();
			psg.noiseLfsr_ = r.pod<u32>();
			psg.noiseCounter_ = r.pod<double>();
			psg.latchedChannel_ = r.pod<u8>();
			psg.isNoise_ = r.pod<bool>();
			psg.isFreq_ = r.pod<bool>();
			psg.writes_ = r.pod<unsigned long long>();
			psg.gain_ = r.pod<int>();
		}

		if (!r.ok() || r.remaining() != 0) {
			error = "corrupt or truncated save-state payload";
			return false;
		}

		// Commit all state only after the complete payload validated.
		frameCount_ = frameCount;
		totalCycles_ = totalCycles;
		audioAccumulator_ = audioAccumulator;
		bassBoost_ = bassBoost;
		bassL_ = bassL;
		bassR_ = bassR;
		droppedAudioSamples_ = 0;
		state_ = cpu;
		state_.bus = &bus_;
		framebuffer_.pixels = std::move(pixels);

		bus_.workRam_ = workRam;
		bus_.z80Ram_ = z80Ram;
		bus_.sram_ = std::move(sram);
		bus_.sramStart_ = sramStart;
		bus_.sramEnd_ = sramEnd;
		bus_.sramMode_ = static_cast<Bus::SramMode>(sramMode);
		bus_.sramDirty_ = true; // persist restored SRAM even if the state was clean
		bus_.romBanking_ = romBanking;
		bus_.romBanks_ = romBanks;
		bus_.eepromMode_ = eepromMode;
		bus_.eepromState_ = static_cast<Bus::EepromState>(eepromState);
		bus_.eepromPrevSk_ = eepromPrevSk;
		bus_.eepromPrevDi_ = eepromPrevDi;
		bus_.eepromCmdShift_ = eepromCmdShift;
		bus_.eepromCmdBits_ = eepromCmdBits;
		bus_.eepromAddr_ = eepromAddr;
		bus_.eepromWriteOp_ = eepromWriteOp;
		bus_.eepromReadyRead_ = eepromReadyRead;
		bus_.eepromBitPos_ = eepromBitPos;
		bus_.eepromSampled_ = eepromSampled;
		bus_.eepromShiftReg_ = eepromShiftReg;
		bus_.eepromInBits_ = eepromInBits;
		bus_.z80RamWrites_ = z80RamWrites;
		bus_.z80BankAddr_ = z80BankAddr;
		bus_.z80BusRequested_ = z80BusRequested;
		bus_.z80BusGranted_ = z80BusGranted;
		bus_.z80ResetReleased_ = z80ResetReleased;
		bus_.version_ = busVersion;
		bus_.z80Accesses_ = z80Accesses;
		bus_.z80OutPorts_ = z80OutPorts;
		bus_.z80InPorts_ = z80InPorts;
		bus_.ioWrites_ = ioWrites;
		bus_.cpu_ = &state_;
		bus_.pads_.ports_ = padPorts;

		Vdp &v = bus_.vdp_;
		v.vram_ = vram;
		v.cram_ = cram;
		v.vsram_ = vsram;
		v.reg_ = regs;
		v.address_ = vdpAddress;
		v.code_ = vdpCode;
		v.controlLatch_ = vdpControlLatch;
		v.status_ = vdpStatus;
		v.hvLatch_ = vdpHvLatch;
		v.hvLatched_ = vdpHvLatched;
		v.pal_ = vdpPal;
		v.vintPending_ = vdpVintPending;
		v.hintPending_ = vdpHintPending;
		v.z80VintPending_ = vdpZ80VintPending;
		v.line_ = vdpLine;
		v.hintCounter_ = vdpHintCounter;
		v.dmaBusy_ = vdpDmaBusy;
		v.dmaBusyUntil_ = vdpDmaBusyUntil;
		v.fillValue_ = vdpFillValue;
		v.pendingFill_ = vdpPendingFill;
		v.pendingFillLen_ = vdpPendingFillLen;
		v.pendingFillDest_ = vdpPendingFillDest;
		v.pendingFillSourceReg_ = vdpPendingFillSourceReg;
		v.pendingFillCode_ = vdpPendingFillCode;
		v.frameCount_ = vdpFrameCount;
		v.dmaTransfers_ = vdpDmaTransfers;
		v.dmaBytes_ = vdpDmaBytes;
		v.controlWrites_ = vdpControlWrites;
		v.dataWrites_ = vdpDataWrites;
		v.vramWrites_ = vdpVramWrites;
		v.cramWrites_ = vdpCramWrites;
		v.dataByteWrites_ = vdpDataByteWrites;
		v.dataLatch_ = vdpDataLatch;
		v.vsramWrites_ = vdpVsramWrites;
		v.registerWrites_ = vdpRegisterWrites;
		v.dmaRequests_ = vdpDmaRequests;
		v.dmaRejected_ = vdpDmaRejected;
		v.lastCode_ = vdpLastCode;
		v.prevHscrollA_ = prevHscrollA;
		v.prevHscrollB_ = prevHscrollB;
		v.prevVscrollA_ = prevVscrollA;
		v.prevVscrollB_ = prevVscrollB;
		v.sceneMotionValid_ = vdpSceneMotionValid;
		v.bus_ = &bus_;

		if (hasZ80) {
			Z80 &z = *bus_.z80_;
			z.a_ = z80State.a_;
			z.f_ = z80State.f_;
			z.b_ = z80State.b_;
			z.c_ = z80State.c_;
			z.d_ = z80State.d_;
			z.e_ = z80State.e_;
			z.h_ = z80State.h_;
			z.l_ = z80State.l_;
			z.a2_ = z80State.a2_;
			z.f2_ = z80State.f2_;
			z.b2_ = z80State.b2_;
			z.c2_ = z80State.c2_;
			z.d2_ = z80State.d2_;
			z.e2_ = z80State.e2_;
			z.h2_ = z80State.h2_;
			z.l2_ = z80State.l2_;
			z.ix_ = z80State.ix_;
			z.iy_ = z80State.iy_;
			z.sp_ = z80State.sp_;
			z.pc_ = z80State.pc_;
			z.i_ = z80State.i_;
			z.r_ = z80State.r_;
			z.iff1_ = z80State.iff1_;
			z.iff2_ = z80State.iff2_;
			z.im_ = z80State.im_;
			z.halted_ = z80State.halted_;
			z.irq_ = z80State.irq_;
			z.nmiPending_ = z80State.nmiPending_;
			z.cycles_ = z80State.cycles_;
			z.instructions_ = z80State.instructions_;
			z.opCycles_ = z80State.opCycles_;
			z.prefix_ = z80State.prefix_;
			z.ixDisp_ = z80State.ixDisp_;
			z.blockRepeat_ = z80State.blockRepeat_;
			z.bus_ = &bus_;
			z.error_ = nullptr;
			z.recentPc_.clear();
			z.reportedInvalidPc_ = false;
		}
		if (hasYm) {
			*bus_.ym_ = ymState;
		}
		if (hasPsg) {
			*bus_.psg_ = psgState;
		}
		started_ = true;
		running_ = true;
		lastError_.clear();
		audioMixer_.reset();
		error.clear();
		return true;
	}

	bool Machine::saveStateToFile(const std::string &path, std::string &error) const {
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
			error = "cannot create save state: " + path;
			return false;
		}
		out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		out.flush();
		const bool ok = static_cast<bool>(out);
		out.close();
		if (!ok) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "failed to write save state: " + path;
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "cannot replace save state: " + path;
			return false;
		}
		error.clear();
		return true;
	}

	bool Machine::loadStateFromFile(const std::string &path, std::string &error) {
		std::ifstream in(toWide(path), std::ios::binary | std::ios::ate);
		if (!in) {
			error = "cannot open save state: " + path;
			return false;
		}
		const auto fileSize = in.tellg();
		if (fileSize <= 0 || static_cast<u64>(fileSize) > kStateLimit) {
			error = "save state is empty or too large: " + path;
			return false;
		}
		std::vector<u8> bytes(static_cast<size_t>(fileSize));
		in.seekg(0);
		in.read(reinterpret_cast<char *>(bytes.data()), fileSize);
		if (!in) {
			error = "failed to read save state: " + path;
			return false;
		}
		return loadStateFromMemory(bytes.data(), bytes.size(), error);
	}

} // namespace RetroRecomp
