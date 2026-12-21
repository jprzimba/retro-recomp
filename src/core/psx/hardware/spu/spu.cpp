#include "core/psx/hardware/spu/spu.h"
#include "core/psx/cpu/interrupt.h"
#include <algorithm>
#include <cstring>

namespace RetroRecomp::psx::spu {
	namespace {
		// PSX ADPCM predictor coefficients (positive / negative taps).
		constexpr s32 kPredictorPos[5] = { 0, 60, 115, 98, 122 };
		constexpr s32 kPredictorNeg[5] = { 0, 0, -52, -55, -60 };

		// 4-point Gaussian interpolation table from the PSX SPU (512 15-bit
		// signed entries used as four shifted 128-entry quadrants).
		constexpr s32 kGauss[512] = {
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			-1,
			0,
			0,
			0,
			0,
			0,
			0,
			0,
			1,
			1,
			1,
			1,
			2,
			2,
			2,
			3,
			3,
			3,
			4,
			4,
			5,
			5,
			6,
			7,
			7,
			8,
			9,
			9,
			10,
			11,
			12,
			13,
			14,
			15,
			16,
			17,
			18,
			19,
			21,
			22,
			24,
			25,
			27,
			28,
			30,
			32,
			33,
			35,
			37,
			39,
			41,
			44,
			46,
			48,
			51,
			53,
			56,
			58,
			61,
			64,
			67,
			70,
			73,
			77,
			80,
			84,
			87,
			91,
			95,
			99,
			103,
			107,
			111,
			116,
			120,
			125,
			130,
			135,
			140,
			145,
			150,
			156,
			161,
			167,
			173,
			179,
			186,
			192,
			199,
			205,
			212,
			219,
			227,
			234,
			242,
			250,
			257,
			266,
			274,
			283,
			291,
			300,
			309,
			319,
			328,
			338,
			348,
			358,
			369,
			379,
			390,
			401,
			412,
			424,
			436,
			448,
			460,
			473,
			485,
			498,
			512,
			525,
			539,
			553,
			567,
			582,
			597,
			612,
			627,
			643,
			659,
			675,
			692,
			708,
			726,
			743,
			761,
			779,
			797,
			816,
			835,
			854,
			874,
			894,
			914,
			935,
			956,
			977,
			999,
			1020,
			1043,
			1066,
			1089,
			1112,
			1136,
			1160,
			1184,
			1209,
			1234,
			1260,
			1286,
			1312,
			1339,
			1366,
			1394,
			1422,
			1450,
			1479,
			1508,
			1537,
			1567,
			1598,
			1628,
			1660,
			1691,
			1723,
			1756,
			1789,
			1822,
			1856,
			1890,
			1924,
			1959,
			1995,
			2031,
			2067,
			2104,
			2141,
			2179,
			2217,
			2256,
			2295,
			2334,
			2374,
			2415,
			2456,
			2497,
			2539,
			2582,
			2624,
			2668,
			2712,
			2756,
			2801,
			2846,
			2892,
			2938,
			2985,
			3032,
			3079,
			3128,
			3176,
			3225,
			3275,
			3325,
			3376,
			3427,
			3479,
			3531,
			3584,
			3637,
			3691,
			3745,
			3799,
			3855,
			3910,
			3967,
			4023,
			4081,
			4138,
			4197,
			4255,
			4315,
			4374,
			4435,
			4495,
			4557,
			4619,
			4681,
			4744,
			4807,
			4871,
			4935,
			5000,
			5065,
			5131,
			5197,
			5264,
			5332,
			5399,
			5468,
			5536,
			5606,
			5676,
			5746,
			5817,
			5888,
			5959,
			6032,
			6104,
			6177,
			6251,
			6325,
			6400,
			6475,
			6550,
			6626,
			6702,
			6779,
			6856,
			6934,
			7012,
			7091,
			7170,
			7249,
			7329,
			7409,
			7490,
			7571,
			7653,
			7735,
			7817,
			7900,
			7983,
			8066,
			8150,
			8234,
			8319,
			8404,
			8489,
			8575,
			8661,
			8748,
			8834,
			8922,
			9009,
			9097,
			9185,
			9273,
			9362,
			9451,
			9541,
			9630,
			9720,
			9811,
			9901,
			9992,
			10083,
			10174,
			10266,
			10358,
			10450,
			10542,
			10635,
			10727,
			10820,
			10913,
			11007,
			11100,
			11194,
			11288,
			11382,
			11476,
			11571,
			11665,
			11760,
			11855,
			11950,
			12045,
			12140,
			12236,
			12331,
			12427,
			12522,
			12618,
			12714,
			12809,
			12905,
			13001,
			13097,
			13193,
			13289,
			13385,
			13481,
			13577,
			13673,
			13769,
			13865,
			13961,
			14056,
			14152,
			14248,
			14343,
			14439,
			14534,
			14630,
			14725,
			14820,
			14915,
			15010,
			15104,
			15199,
			15293,
			15387,
			15481,
			15575,
			15669,
			15762,
			15855,
			15948,
			16041,
			16133,
			16226,
			16317,
			16409,
			16500,
			16592,
			16682,
			16773,
			16863,
			16953,
			17042,
			17131,
			17220,
			17308,
			17396,
			17484,
			17571,
			17658,
			17744,
			17830,
			17916,
			18001,
			18086,
			18170,
			18254,
			18337,
			18420,
			18502,
			18584,
			18665,
			18746,
			18826,
			18905,
			18985,
			19063,
			19141,
			19219,
			19295,
			19372,
			19447,
			19522,
			19597,
			19671,
			19744,
			19816,
			19888,
			19959,
			20030,
			20100,
			20169,
			20238,
			20306,
			20373,
			20439,
			20505,
			20570,
			20634,
			20698,
			20760,
			20822,
			20884,
			20944,
			21004,
			21063,
			21121,
			21178,
			21235,
			21290,
			21345,
			21399,
			21452,
			21505,
			21556,
			21607,
			21657,
			21706,
			21754,
			21801,
			21848,
			21893,
			21938,
			21982,
			22025,
			22066,
			22107,
			22148,
			22187,
			22225,
			22262,
			22299,
			22334,
			22369,
			22402,
			22435,
			22467,
			22498,
			22527,
			22556,
			22584,
			22611,
			22637,
			22662,
			22686,
			22709,
			22731,
			22752,
			22772,
			22791,
			22809,
			22826,
			22842,
			22857,
			22872,
			22885,
			22897,
			22908,
			22918,
			22927,
			22935,
			22942,
			22948,
			22953,
			22957,
			22960,
			22962,
			22963,
		};

		inline s32 signExtend4(u8 nibble) {
			const s32 v = nibble & 0xF;
			return (v & 8) ? (v - 16) : v;
		}

		// Decodes one 16-byte PSX ADPCM block into 28 signed 16-bit samples.
		bool decodeAdpcmBlock(const u8* block, s16* out, s16 &hist1, s16 &hist2, u8 &flags) {
			const u8 header = block[0];
			flags = block[1];
			const int shift = header & 0x0F;
			const int filter = (header >> 4) & 0x0F;
			if (filter > 4) {
				return false;
			}
			const s32 f0 = kPredictorPos[filter];
			const s32 f1 = kPredictorNeg[filter];
			s32 h1 = hist1;
			s32 h2 = hist2;
			for (int i = 0; i < 28; ++i) {
				const u8 byte = block[2 + (i >> 1)];
				const u8 nibble = (i & 1) ? static_cast<u8>(byte >> 4) : static_cast<u8>(byte & 0x0F);
				s32 s = signExtend4(nibble);
				// (signed nibble << 12) >> shift; shift 12..15 is valid on
				// hardware and must not collapse to a sign bit.
				s = (s * 4096) >> shift;
				s += ((h1 * f0) + (h2 * f1) + 32) >> 6;
				s = std::clamp(s, -32768, 32767);
				out[i] = static_cast<s16>(s);
				h2 = h1;
				h1 = s;
			}
			hist1 = static_cast<s16>(h1);
			hist2 = static_cast<s16>(h2);
			return true;
		}

		// Direct-mode volume register: bit 15 clear, bits 14..0 are a signed
		// 15-bit value representing hardware volume / 2 (-0x4000..+0x3FFF).
		inline s32 decodeDirectVolume(u16 value) {
			return static_cast<s16>(static_cast<u16>(value << 1));
		}
	} // namespace

	Spu::Spu() {
		regs_.fill(0);
		pending_.reserve(8192);
		reset();
	}

	void Spu::reset() {
		std::fill(ram_.begin(), ram_.end(), byte { 0 });
		voices_.fill(Voice {});
		regs_.fill(0);
		mainVolumeLeft_ = VolumeState {};
		mainVolumeRight_ = VolumeState {};
		cdAudioVolumeLeft_ = 0;
		cdAudioVolumeRight_ = 0;
		cdAudioRead_ = 0;
		cdAudioWrite_ = 0;
		cdAudioCount_ = 0;
		std::fill(cdAudioRing_.begin(), cdAudioRing_.end(), s16 { 0 });
		transferAddress_ = 0;
		control_ = 0;
		status_ = 0;
		irqAddress_ = 0;
		irqPending_ = false;
		cycleAccumulator_ = 0;
		voiceOnMask_ = 0;
		endx_ = 0;
		pending_.clear();
		mixedFrames_ = 0;
	}

	u16 Spu::readReg(u32 offset) const {
		if (offset >= kRegistersSize) {
			return 0;
		}
		if (offset < 0x180) {
			const u32 v = offset / 0x10;
			const u32 reg = (offset % 0x10) / 2;
			if (v < kVoiceCount) {
				const Voice &voice = voices_[v];
				switch (reg) {
					case 0:
						return voice.volumeLeft.reg;
					case 1:
						return voice.volumeRight.reg;
					case 2:
						return voice.pitch;
					case 3:
						return voice.startAddress;
					case 4:
						return voice.adsrLow;
					case 5:
						return voice.adsrHigh;
					case 6:
						return static_cast<u16>(std::clamp<s32>(voice.env, 0, 0x7FFF));
					case 7:
						return voice.repeatAddress;
					default:
						break;
				}
			}
		}
		switch (offset) {
			case 0x19C: // ENDX0
				return static_cast<u16>(endx_ & 0xFFFFu);
			case 0x19E: // ENDX1
				return static_cast<u16>((endx_ >> 16) & 0xFFu);
			case 0x1AE: // STATX: applied mode bits plus IRQ9 flag (busy remains clear)
				return static_cast<u16>((control_ & 0x003Fu) | (irqPending_ ? 0x0040u : 0u));
			case 0x1B8: // MVOLXL live main volume
				return static_cast<u16>(static_cast<s16>(std::clamp<s32>(mainVolumeLeft_.level, -32768, 32767)));
			case 0x1BA: // MVOLXR live main volume
				return static_cast<u16>(static_cast<s16>(std::clamp<s32>(mainVolumeRight_.level, -32768, 32767)));
			case 0x1B0: // AVOLL (CD-ROM input volume left)
				return static_cast<u16>(cdAudioVolumeLeft_);
			case 0x1B2: // AVOLR (CD-ROM input volume right)
				return static_cast<u16>(cdAudioVolumeRight_);
			default:
				break;
		}
		if (offset >= 0x200 && offset < 0x260) {
			// 1F801E00 + 4*N: live voice volume left/right.
			const u32 v = (offset - 0x200) / 4;
			if (v < kVoiceCount) {
				const VolumeState &volume = (offset & 2u) ? voices_[v].volumeRight : voices_[v].volumeLeft;
				return static_cast<u16>(static_cast<s16>(std::clamp<s32>(volume.level, -32768, 32767)));
			}
		}
		return regs_[(offset >> 1) & 0x1FF];
	}

	void Spu::writeVolume(VolumeState &volume, u16 value) {
		volume.reg = value;
		if ((value & 0x8000u) == 0) {
			volume.level = decodeDirectVolume(value);
			volume.counter = 0;
		} else {
			// Sweep mode keeps the current live level as its start point.
			volume.counter = 0;
		}
	}

	void Spu::writeReg(u32 offset, u16 value) {
		if (offset >= kRegistersSize) {
			return;
		}
		if (offset < 0x180) {
			const u32 v = offset / 0x10;
			const u32 reg = (offset % 0x10) / 2;
			if (v < kVoiceCount) {
				Voice &voice = voices_[v];
				switch (reg) {
					case 0:
						writeVolume(voice.volumeLeft, value);
						break;
					case 1:
						writeVolume(voice.volumeRight, value);
						break;
					case 2:
						voice.pitch = value;
						break;
					case 3:
						voice.startAddress = value;
						break;
					case 4:
						voice.adsrLow = value;
						break;
					case 5:
						voice.adsrHigh = value;
						break;
					case 6:
						// ENVX manual jump to a volume level.
						voice.env = std::clamp<s32>(static_cast<s16>(value), 0, 0x7FFF);
						break;
					case 7:
						// LSAX (repeat address register, in 8-byte units).
						voice.repeatAddress = value;
						break;
					default:
						break;
				}
			}
			regs_[(offset >> 1) & 0x1FF] = value;
			return;
		}
		regs_[(offset >> 1) & 0x1FF] = value;
		// Register offsets are relative to $1F801C00: main volume $1D80 is
		// offset $180, key-on $188, transfer address $1A6, FIFO $1A8, control $1AA.
		switch (offset) {
			case 0x180: // main volume L
				writeVolume(mainVolumeLeft_, value);
				break;
			case 0x182: // main volume R
				writeVolume(mainVolumeRight_, value);
				break;
			case 0x1B0: // AVOLL (CD-ROM input volume left)
				cdAudioVolumeLeft_ = static_cast<s16>(value);
				break;
			case 0x1B2: // AVOLR (CD-ROM input volume right)
				cdAudioVolumeRight_ = static_cast<s16>(value);
				break;
			case 0x188: // key on low (voices 0..15)
				keyOn(static_cast<u32>(value));
				break;
			case 0x18A: // key on high (voices 16..23)
				keyOn((static_cast<u32>(value) & 0xFFu) << 16);
				break;
			case 0x18C: // key off low (voices 0..15)
				keyOff(static_cast<u32>(value));
				break;
			case 0x18E: // key off high (voices 16..23)
				keyOff((static_cast<u32>(value) & 0xFFu) << 16);
				break;
			case 0x1A4: // IRQ address (in 8-byte units)
				irqAddress_ = static_cast<u16>((static_cast<u32>(value) * 8u) & (kRamSize - 1));
				break;
			case 0x1A6: // transfer address (in 8-byte units)
				transferAddress_ = (static_cast<u32>(value) * 8u) & (kRamSize - 1);
				break;
			case 0x1A8: // transfer data FIFO (16-bit data port)
				writeRamByte(transferAddress_, static_cast<u8>(value & 0xFF));
				writeRamByte(transferAddress_ + 1, static_cast<u8>(value >> 8));
				transferAddress_ = (transferAddress_ + 2) & (kRamSize - 1);
				break;
			case 0x1AA: // SPU control (ATTR)
				control_ = value;
				if ((value & 0x8000u) == 0) {
					// SPU disabled: hardware keys off every voice immediately,
					// ignores Key On writes and forces the ADSR level to zero.
					for (Voice &voice : voices_) {
						voice.active = false;
						voice.phase = AdsrPhase::Off;
						voice.env = 0;
						voice.envCounter = 0;
						voice.blockLoaded = false;
					}
					voiceOnMask_ = 0;
				}
				if ((value & 0x0040u) == 0) {
					irqPending_ = false;
				}
				status_ = static_cast<u16>(value & 0x003F);
				break;
			case 0x1AC: // transfer control (RAM_CTRL)
				break;
			case 0x1AE: // status register is read-only
				break;
			default:
				break;
		}
	}

	void Spu::writeReg32(u32 offset, u32 value) {
		const u16 lo = static_cast<u16>(value & 0xFFFF);
		const u16 hi = static_cast<u16>(value >> 16);
		if (offset == 0x1A8) {
			// A 32-bit store to the data port writes two halfwords to the
			// FIFO, not FIFO + ATTR control.
			writeReg(0x1A8, lo);
			writeReg(0x1A8, hi);
			return;
		}
		writeReg(offset, lo);
		if (offset + 2 < kRegistersSize) {
			writeReg(offset + 2, hi);
		}
	}

	void Spu::dmaWrite(u32 word) {
		// DMA channel 4 writes a 32-bit little-endian word into SPU RAM and
		// advances the internal transfer address by four bytes.
		writeRamByte(transferAddress_, static_cast<u8>(word & 0xFF));
		writeRamByte(transferAddress_ + 1, static_cast<u8>((word >> 8) & 0xFF));
		writeRamByte(transferAddress_ + 2, static_cast<u8>((word >> 16) & 0xFF));
		writeRamByte(transferAddress_ + 3, static_cast<u8>((word >> 24) & 0xFF));
		transferAddress_ = (transferAddress_ + 4) & (kRamSize - 1);
	}

	u32 Spu::dmaRead() {
		const u32 addr = transferAddress_ & (kRamSize - 1);
		const u32 word = static_cast<u32>(ram_[addr])
			| (static_cast<u32>(ram_[(addr + 1) & (kRamSize - 1)]) << 8)
			| (static_cast<u32>(ram_[(addr + 2) & (kRamSize - 1)]) << 16)
			| (static_cast<u32>(ram_[(addr + 3) & (kRamSize - 1)]) << 24);
		transferAddress_ = (addr + 4) & (kRamSize - 1);
		return word;
	}

	void Spu::triggerIrqIfMatched(u32 blockAddress) {
		if (!interrupts_ || irqPending_) {
			return;
		}
		if ((control_ & 0x8040u) != 0x8040u) {
			return;
		}
		if ((blockAddress & (kRamSize - 1)) != (static_cast<u32>(irqAddress_) & (kRamSize - 1))) {
			return;
		}
		irqPending_ = true;
		interrupts_->trigger(cpu::IrqType::SPU);
	}

	void Spu::keyOn(u32 voiceMask) {
		if ((control_ & 0x8000u) == 0) {
			// Key On is ignored while the SPU is disabled (SPUCNT bit15=0).
			return;
		}
		voiceOnMask_ = (voiceOnMask_ | voiceMask) & 0xFFFFFFu;
		for (u32 v = 0; v < kVoiceCount; ++v) {
			if ((voiceMask & (1u << v)) == 0) {
				continue;
			}
			Voice &voice = voices_[v];
			voice.active = true;
			voice.phase = AdsrPhase::Attack;
			// ADPCM blocks are 16 bytes; bit0 of the 8-byte-unit start address
			// is ignored by hardware (always 16-byte aligned).
			const u16 alignedStart = static_cast<u16>(voice.startAddress & ~1u);
			voice.curAddress = (static_cast<u32>(alignedStart) * 8u) & (kRamSize - 1);
			voice.repeatAddress = alignedStart;
			voice.blockLoaded = false;
			voice.blockFlags = 0;
			voice.hist1 = 0;
			voice.hist2 = 0;
			voice.tail[0] = 0;
			voice.tail[1] = 0;
			voice.tail[2] = 0;
			voice.decoded[0] = 0;
			voice.pitchCounter = 0;
			voice.env = 0;
			voice.envCounter = 0;
			endx_ &= ~(1u << v);
		}
	}

	void Spu::keyOff(u32 voiceMask) {
		for (u32 v = 0; v < kVoiceCount; ++v) {
			if ((voiceMask & (1u << v)) == 0) {
				continue;
			}
			Voice &voice = voices_[v];
			voiceOnMask_ &= ~(1u << v);
			if (voice.active && voice.phase != AdsrPhase::Off && voice.phase != AdsrPhase::Release) {
				voice.phase = AdsrPhase::Release;
				voice.envCounter = 0;
			}
		}
	}

	bool Spu::decodeBlock(Voice &v) {
		const u32 addr = v.curAddress & (kRamSize - 1);
		// Blocks can straddle the end of SPU RAM; hardware wraps around to
		// address 0 instead of reading past the 512 KiB array.
		u8 wrapped[16];
		const u8* block = ram_.data() + addr;
		if (addr + 16u > kRamSize) {
			for (u32 i = 0; i < 16u; ++i) {
				wrapped[i] = ram_[(addr + i) & (kRamSize - 1)];
			}
			block = wrapped;
		}
		const u8 blockFlags = block[1];
		v.blockAddress = addr;
		v.blockFlags = blockFlags;
		triggerIrqIfMatched(addr);
		if (blockFlags & 0x04u) {
			// Loop-Start flag copies the current block address to LSAX.
			v.repeatAddress = static_cast<u16>((addr >> 3) & 0xFFFFu);
		}
		u8 decodedFlags = 0;
		if (!decodeAdpcmBlock(block, v.decoded, v.hist1, v.hist2, decodedFlags)) {
			v.active = false;
			v.blockLoaded = false;
			return false;
		}
		v.blockFlags = decodedFlags;
		v.curAddress = (addr + 16u) & (kRamSize - 1);
		v.blockLoaded = true;
		return true;
	}

	void Spu::stepVolume(VolumeState &volume) {
		if ((volume.reg & 0x8000u) == 0) {
			return;
		}
		const u16 reg = volume.reg;
		const bool exponential = (reg & 0x4000u) != 0;
		const bool decreasing = (reg & 0x2000u) != 0;
		const bool negativePhase = (reg & 0x1000u) != 0;
		const u32 shift = (reg >> 2) & 0x1Fu;
		const u32 stepValue = reg & 0x3u;

		// Hardware sweep volume uses the same envelope generator as ADSR with
		// a fixed rate mask of 0x7F and a signed current level. Bit 13/12
		// control direction/phase, and bit 14 selects the exponential curve.
		const s32 baseStep = 7 - static_cast<s32>(stepValue);
		const bool invertStep = (decreasing != negativePhase) || (decreasing && exponential);
		s32 step = invertStep ? ~baseStep : baseStep;
		u32 counterInc = 0x8000u;
		if (shift < 11) {
			step *= (1 << (11 - shift));
		} else if (shift > 11) {
			counterInc >>= (shift - 11);
			// Rate 0x7F never ticks; all other rates tick at least once per
			// 32768-sample counter wrap.
			if ((reg & 0x7Fu) != 0x7Fu) {
				counterInc = std::max<u32>(counterInc, 1u);
			}
		}

		u32 thisInc = counterInc;
		s32 thisStep = step;
		if (exponential) {
			if (decreasing) {
				thisStep = (thisStep * volume.level) >> 15;
			} else if (volume.level >= 0x6000) {
				if (shift < 10) {
					thisStep >>= 2;
				} else if (shift > 11) {
					thisInc >>= 2;
				} else {
					thisStep >>= 1;
					thisInc >>= 1;
				}
			}
		}
		volume.counter = (volume.counter + thisInc) & 0xFFFFu;
		if ((volume.counter & 0x8000u) == 0) {
			return;
		}
		volume.counter = 0;
		const s32 newLevel = volume.level + thisStep;
		if (!decreasing) {
			volume.level = std::clamp(newLevel, -32768, 32767);
		} else if (negativePhase && (!exponential || volume.level < 0)) {
			volume.level = std::clamp(newLevel, -32768, 0);
		} else {
			volume.level = std::max(newLevel, 0);
		}
	}

	void Spu::stepEnvelope(Voice &v) {
		if (v.phase == AdsrPhase::Off) {
			return;
		}
		if (v.phase == AdsrPhase::Decay) {
			const s32 sustainLevel = (static_cast<s32>(v.adsrLow & 0x0Fu) + 1) * 0x800;
			if (sustainLevel >= 0x8000) {
				v.phase = AdsrPhase::Sustain;
				v.envCounter = 0;
				return;
			}
		}
		u32 shift = 0;
		u32 stepValue = 0;
		bool exponential = false;
		bool decreasing = false;
		switch (v.phase) {
			case AdsrPhase::Attack:
				shift = (v.adsrLow >> 10) & 0x1Fu;
				stepValue = (v.adsrLow >> 8) & 0x3u;
				exponential = (v.adsrLow & 0x8000u) != 0;
				decreasing = false;
				break;
			case AdsrPhase::Decay:
				shift = (v.adsrLow >> 4) & 0x0Fu;
				stepValue = 0;
				exponential = true;
				decreasing = true;
				break;
			case AdsrPhase::Sustain:
				shift = (v.adsrHigh >> 8) & 0x1Fu;
				stepValue = (v.adsrHigh >> 6) & 0x3u;
				exponential = (v.adsrHigh & 0x8000u) != 0;
				decreasing = (v.adsrHigh & 0x4000u) != 0;
				break;
			case AdsrPhase::Release:
				shift = v.adsrHigh & 0x1Fu;
				stepValue = 0;
				exponential = (v.adsrHigh & 0x0020u) != 0;
				decreasing = true;
				break;
			default:
				return;
		}
		s32 step = 7 - static_cast<s32>(stepValue);
		if (decreasing) {
			step = ~step;
		}
		if (shift < 11) {
			step <<= (11 - shift);
		}
		u32 counterInc = (shift > 11) ? (0x8000u >> (shift - 11)) : 0x8000u;
		if (exponential && !decreasing && v.env > 0x6000) {
			if (shift < 10) {
				step >>= 2;
			} else if (shift >= 11) {
				counterInc >>= 2;
			} else {
				step >>= 1;
				counterInc >>= 1;
			}
		} else if (exponential && decreasing) {
			step = (step * v.env) >> 15;
		}
		if ((stepValue | (shift << 2)) != 0x7Fu) {
			if (counterInc < 1) {
				counterInc = 1;
			}
		}
		v.envCounter = (v.envCounter + counterInc) & 0xFFFFu;
		if ((v.envCounter & 0x8000u) == 0) {
			return;
		}
		v.envCounter &= 0x7FFFu;
		v.env += step;
		if (decreasing) {
			if (v.env < 0) {
				v.env = 0;
			}
		} else if (v.env > 0x7FFF) {
			v.env = 0x7FFF;
		}
		switch (v.phase) {
			case AdsrPhase::Attack:
				if (v.env >= 0x7FFF) {
					v.env = 0x7FFF;
					const s32 sustainLevel = (static_cast<s32>(v.adsrLow & 0x0Fu) + 1) * 0x800;
					v.phase = (sustainLevel >= 0x8000) ? AdsrPhase::Sustain : AdsrPhase::Decay;
					v.envCounter = 0;
				}
				break;
			case AdsrPhase::Decay: {
				const s32 sustainLevel = std::min<s32>(0x7FFF, (static_cast<s32>(v.adsrLow & 0x0Fu) + 1) * 0x800);
				if (v.env <= sustainLevel) {
					v.phase = AdsrPhase::Sustain;
					v.envCounter = 0;
				}
				break;
			}
			case AdsrPhase::Sustain:
				break;
			case AdsrPhase::Release:
				if (v.env <= 0) {
					v.env = 0;
					v.phase = AdsrPhase::Off;
					v.active = false;
					v.blockLoaded = false;
				}
				break;
			default:
				break;
		}
	}

	void Spu::renderSample() {
		// SPU enable (bit15) and unmute (bit14) gate the mixed output; voices
		// still advance while muted so key-on timing stays deterministic.
		const bool enabled = (control_ & 0xC000u) == 0xC000u;
		s32 outL = 0;
		s32 outR = 0;
		for (u32 i = 0; i < kVoiceCount; ++i) {
			Voice &v = voices_[i];
			if (!v.active) {
				continue;
			}
			if (!v.blockLoaded) {
				if (!decodeBlock(v)) {
					voiceOnMask_ &= ~(1u << i);
					continue;
				}
			}
			while (v.pitchCounter >= (28u << 12)) {
				v.tail[0] = v.decoded[25];
				v.tail[1] = v.decoded[26];
				v.tail[2] = v.decoded[27];
				v.pitchCounter -= (28u << 12);
				if (v.blockFlags & 0x01u) {
					endx_ |= (1u << i);
					v.curAddress = (static_cast<u32>(v.repeatAddress & ~1u) * 8u) & (kRamSize - 1);
					if ((v.blockFlags & 0x02u) == 0) {
						// End without repeat: jump to repeat address, force
						// release and clear the envelope for immediate silence.
						v.phase = AdsrPhase::Off;
						v.env = 0;
						v.active = false;
						v.blockLoaded = false;
						voiceOnMask_ &= ~(1u << i);
						break;
					}
				}
				if (!decodeBlock(v)) {
					voiceOnMask_ &= ~(1u << i);
					break;
				}
			}
			if (!v.active) {
				continue;
			}
			const u32 idx = v.pitchCounter >> 12;
			const int base = static_cast<int>(idx);
			auto sampleAt = [&v, base](int offset) -> s32 {
				const int pos = base + offset;
				if (pos >= 0) {
					return v.decoded[pos];
				}
				return v.tail[3 + pos];
			};
			const s32 newS = sampleAt(0);
			const s32 oldS = sampleAt(-1);
			const s32 olderS = sampleAt(-2);
			const s32 oldestS = sampleAt(-3);
			const u32 gi = (v.pitchCounter >> 4) & 0xFFu;
			s32 sample = ((kGauss[0xFFu - gi] * oldestS) >> 15)
				+ ((kGauss[0x1FFu - gi] * olderS) >> 15)
				+ ((kGauss[0x100u + gi] * oldS) >> 15)
				+ ((kGauss[gi] * newS) >> 15);
			sample = std::clamp(sample, -32768, 32767);
			const s32 enveloped = (sample * v.env) >> 15;
			stepVolume(v.volumeLeft);
			stepVolume(v.volumeRight);
			if (enabled) {
				outL += (enveloped * v.volumeLeft.level) >> 15;
				outR += (enveloped * v.volumeRight.level) >> 15;
			}
			const u32 step = v.pitch > 0x4000u ? 0x4000u : v.pitch;
			v.pitchCounter += step;
			stepEnvelope(v);
			if (!v.active) {
				voiceOnMask_ &= ~(1u << i);
			}
		}
		// The CD-ROM audio input (CD-DA or decoded XA-ADPCM) is a separate
		// 44.1 kHz stereo stream consumed one frame per output sample. Hardware
		// gates it with ATTR bit 0 and scales it with AVOLL/AVOLR; it is not
		// affected by the SPU mute bit, but still passes through the main volume.
		s16 cdLeft = 0;
		s16 cdRight = 0;
		if (cdAudioCount_ > 0) {
			const u32 index = cdAudioRead_ * 2;
			cdLeft = cdAudioRing_[index];
			cdRight = cdAudioRing_[index + 1];
			cdAudioRead_ = (cdAudioRead_ + 1) % kCdAudioCapacity;
			--cdAudioCount_;
		}
		if ((control_ & 0x0001u) != 0) {
			outL += (static_cast<s32>(cdLeft) * cdAudioVolumeLeft_) >> 15;
			outR += (static_cast<s32>(cdRight) * cdAudioVolumeRight_) >> 15;
		}
		// The voice/CD sum is saturated to 16 bits before the main volume is
		// applied, matching the hardware mixing order; the final product is
		// saturated again after the main volume multiply.
		const s32 summedL = std::clamp(outL, -32768, 32767);
		const s32 summedR = std::clamp(outR, -32768, 32767);
		const s64 mixedL = (static_cast<s64>(summedL) * mainVolumeLeft_.level) >> 15;
		const s64 mixedR = (static_cast<s64>(summedR) * mainVolumeRight_.level) >> 15;
		outL = static_cast<s32>(std::clamp<s64>(mixedL, -32768, 32767));
		outR = static_cast<s32>(std::clamp<s64>(mixedR, -32768, 32767));
		stepVolume(mainVolumeLeft_);
		stepVolume(mainVolumeRight_);
		pending_.push_back(static_cast<s16>(outL));
		pending_.push_back(static_cast<s16>(outR));
		++mixedFrames_;
	}

	void Spu::pushCdAudioFrame(s16 left, s16 right) {
		if (cdAudioCount_ == kCdAudioCapacity) {
			// Drop the oldest frame if the host stalls; keep latency bounded.
			cdAudioRead_ = (cdAudioRead_ + 1) % kCdAudioCapacity;
			--cdAudioCount_;
		}
		const u32 index = cdAudioWrite_ * 2;
		cdAudioRing_[index] = left;
		cdAudioRing_[index + 1] = right;
		cdAudioWrite_ = (cdAudioWrite_ + 1) % kCdAudioCapacity;
		++cdAudioCount_;
	}

	void Spu::clearCdAudioInput() {
		cdAudioRead_ = 0;
		cdAudioWrite_ = 0;
		cdAudioCount_ = 0;
	}

	void Spu::step(u32 systemCycles) {
		if (pending_.size() > static_cast<size_t>(kSampleRate) * 4 * 2) {
			// Avoid unbounded growth if the host does not drain audio. Drop
			// whole stereo frames so the left/right channels stay aligned.
			const size_t dropSamples = (pending_.size() / 4) * 2;
			pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(dropSamples));
		}
		cycleAccumulator_ += systemCycles;
		while (cycleAccumulator_ >= kCyclesPerSample) {
			cycleAccumulator_ -= kCyclesPerSample;
			renderSample();
		}
	}

	u32 Spu::takeSamples(s16* out, u32 maxFrames) {
		if (!out) {
			return 0;
		}
		const u32 available = pendingFrames();
		const u32 frames = std::min(available, maxFrames);
		if (frames > 0) {
			std::memcpy(out, pending_.data(), static_cast<size_t>(frames) * 2 * sizeof(s16));
			pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(frames * 2));
		}
		return frames;
	}

} // namespace RetroRecomp::psx::spu
