#include "core/psx/hardware/spu/spu.h"
#include "core/psx/cpu/interrupt.h"
#include <algorithm>
#include <cstring>

namespace RetroRecomp::psx::spu {
	namespace {
		// PSX ADPCM predictor coefficients (positive / negative taps).
		constexpr s32 kPredictorPos[5] = { 0, 60, 115, 98, 122 };
		constexpr s32 kPredictorNeg[5] = { 0, 0, -52, -55, -60 };

		inline s16 clamp16(s32 v) {
			return static_cast<s16>(std::clamp(v, -32768, 32767));
		}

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
				s = (shift >= 12) ? (s >> 12) : ((s << 12) >> shift);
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

		// PSX volume register: 15-bit signed linear volume (bit 15 is phase
		// invert, ignored by this baseline). Positive values scale up to 0x3FFF.
		inline s32 applyVolume(s32 sample, u16 volume) {
			s32 vol = volume & 0x7FFF;
			if (vol > 0x3FFF) {
				vol = 0x3FFF;
			}
			if (volume & 0x8000) {
				vol = -vol;
			}
			return (sample * vol) / 0x4000;
		}
	} // namespace

	Spu::Spu() {
		regs_.fill(0);
		reset();
	}

	void Spu::reset() {
		std::fill(ram_.begin(), ram_.end(), byte { 0 });
		voices_.fill(Voice {});
		regs_.fill(0);
		transferAddress_ = 0;
		control_ = 0;
		status_ = 0;
		irqAddress_ = 0;
		cycleAccumulator_ = 0;
		voiceOnMask_ = 0;
		pending_.clear();
		mixedFrames_ = 0;
	}

	u8 Spu::readRamByte(u32 addr) const {
		return ram_[addr & (kRamSize - 1)];
	}

	void Spu::writeRamByte(u32 addr, u8 value) {
		ram_[addr & (kRamSize - 1)] = value;
	}

	u16 Spu::readReg(u32 offset) const {
		if (offset >= kRegistersSize) {
			return 0;
		}
		if (offset < 0x180) {
			// Voice registers reflect live state for the current envelope and
			// address where games poll them.
			const u32 v = offset / 0x10;
			const u32 reg = (offset % 0x10) / 2;
			if (v < kVoiceCount) {
				const Voice &voice = voices_[v];
				switch (reg) {
					case 0:
						return voice.volumeLeft;
					case 1:
						return voice.volumeRight;
					case 2:
						return voice.pitch;
					case 3:
						return voice.startAddress;
					case 4:
						return voice.adsrLow;
					case 5:
						return voice.adsrHigh;
					case 6:
						return voice.adsrCurrent;
					case 7:
						return voice.adsrMode;
					default:
						break;
				}
			}
		}
		return regs_[(offset >> 1) & 0x1FF];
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
						voice.volumeLeft = value;
						break;
					case 1:
						voice.volumeRight = value;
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
						voice.adsrCurrent = value;
						break;
					case 7:
						voice.adsrMode = value;
						if (value & 0x0001) {
							// Envelope release bit written directly.
							voice.releasing = true;
						}
						break;
					default:
						break;
				}
				regs_[(offset >> 1) & 0x1FF] = value;
				return;
			}
		}
		regs_[(offset >> 1) & 0x1FF] = value;
		// Register offsets are relative to $1F801C00: main volume $1D80 is
		// offset $180, key-on $188, transfer address $1A6, FIFO $1A8, control $1AA.
		switch (offset) {
			case 0x180:
				regs_[0x180 >> 1] = value;
				break; // main volume L
			case 0x182:
				regs_[0x182 >> 1] = value;
				break; // main volume R
			case 0x188: { // key on low (voices 0..15)
				const u32 mask = static_cast<u32>(value) | (static_cast<u32>(regs_[(0x18A) >> 1]) << 16);
				keyOn(mask);
				break;
			}
			case 0x18A: { // key on high (voices 16..23)
				const u32 mask = static_cast<u32>(regs_[(0x188) >> 1]) | (static_cast<u32>(value) << 16);
				keyOn(mask);
				break;
			}
			case 0x18C: { // key off low
				const u32 mask = static_cast<u32>(value) | (static_cast<u32>(regs_[(0x18E) >> 1]) << 16);
				keyOff(mask);
				break;
			}
			case 0x18E: { // key off high
				const u32 mask = static_cast<u32>(regs_[(0x18C) >> 1]) | (static_cast<u32>(value) << 16);
				keyOff(mask);
				break;
			}
			case 0x1A4: // IRQ address (in 8-byte units)
				irqAddress_ = static_cast<u16>(value * 8);
				break;
			case 0x1A6: // transfer address (in 8-byte units)
				transferAddress_ = static_cast<u32>(value) * 8;
				break;
			case 0x1A8: // transfer data FIFO (16-bit write)
				writeRamByte(transferAddress_, static_cast<u8>(value & 0xFF));
				writeRamByte(transferAddress_ + 1, static_cast<u8>(value >> 8));
				transferAddress_ = (transferAddress_ + 2) & 0x7FFFF;
				break;
			case 0x1AA: // SPU control
				control_ = value;
				status_ = static_cast<u16>((status_ & ~0x003F) | (control_ & 0x003F));
				break;
			case 0x1AC: // transfer control
				break;
			case 0x1AE:
				break;
			default:
				break;
		}
	}

	void Spu::writeReg32(u32 offset, u32 value) {
		writeReg(offset, static_cast<u16>(value & 0xFFFF));
		writeReg(offset + 2, static_cast<u16>(value >> 16));
	}

	void Spu::dmaWrite(u32 word) {
		// FIFO DMA write: a 32-bit word is four bytes at the transfer address.
		// Some games/DMA configurations deliver words; BIOS upload also uses
		// 16-bit CPU writes through 1DA8.
		const u16 lo = static_cast<u16>(word & 0xFFFF);
		const u16 hi = static_cast<u16>(word >> 16);
		writeReg(0x1DA8, lo);
		writeReg(0x1DA8, hi);
	}

	void Spu::keyOn(u32 voiceMask) {
		voiceOnMask_ |= voiceMask;
		for (u32 v = 0; v < kVoiceCount; ++v) {
			if ((voiceMask & (1u << v)) == 0) {
				continue;
			}
			Voice &voice = voices_[v];
			voice.active = true;
			voice.releasing = false;
			voice.curAddress = (static_cast<u32>(voice.startAddress) * 8) & 0x7FFFF;
			voice.loopAddress = voice.curAddress;
			voice.hist1 = 0;
			voice.hist2 = 0;
			voice.blockSampleIndex = 28;
			voice.frac = 0;
			voice.env = 0;
			voice.envPhaseSamples = 0;
		}
	}

	void Spu::keyOff(u32 voiceMask) {
		for (u32 v = 0; v < kVoiceCount; ++v) {
			if (voiceMask & (1u << v)) {
				voices_[v].releasing = true;
				voiceOnMask_ &= ~(1u << v);
			}
		}
	}

	bool Spu::decodeBlock(Voice &v) {
		const u8* block = ram_.data() + (v.curAddress & (kRamSize - 1));
		u8 flags = 0;
		if (!decodeAdpcmBlock(block, v.decoded, v.hist1, v.hist2, flags)) {
			v.active = false;
			return false;
		}
		if (flags & 0x04) { // loop start marker
			v.loopAddress = v.curAddress;
		}
		v.curAddress = (v.curAddress + 16) & 0x7FFFF;
		if (flags & 0x01) { // end flag
			if (flags & 0x02) { // repeat
				v.curAddress = v.loopAddress;
			} else {
				// One-shot end: stop after this block has played. Mark by
				// setting the next block as the same end on the following fetch.
				v.releasing = true;
			}
		}
		v.blockSampleIndex = 0;
		return true;
	}

	void Spu::renderSample() {
		// Mix only when SPU is enabled (control bit 15 unmute), or keep silence
		// while the BIOS configures registers.
		const bool enabled = (control_ & 0x8000) != 0;
		s32 outL = 0;
		s32 outR = 0;
		if (enabled) {
			for (u32 i = 0; i < kVoiceCount; ++i) {
				Voice &v = voices_[i];
				if (!v.active) {
					continue;
				}
				// Fetch decoded samples at the requested pitch (12-bit fraction).
				if (v.blockSampleIndex >= 28) {
					if (!decodeBlock(v)) {
						continue;
					}
					if (v.releasing && v.curAddress == v.loopAddress) {
						// One-shot sample reached end: silence on next wrap.
					}
				}
				const s16 sample = v.decoded[std::min<u32>(v.blockSampleIndex, 27)];
				const s32 enveloped = (static_cast<s32>(sample) * v.env) >> 15;

				// Simple ADSR envelope.
				++v.envPhaseSamples;
				const s32 sustainLevel = static_cast<s32>((v.adsrLow & 0x0F)) * 0x800; // 0..0xF -> 0..0x7800
				if (v.releasing) {
					v.env -= 64;
					if (v.env <= 0) {
						v.env = 0;
						v.active = false;
						voiceOnMask_ &= ~(1u << i);
					}
				} else if (v.env < sustainLevel) {
					v.env += 128;
					if (v.env > sustainLevel) {
						v.env = sustainLevel;
					}
				} else {
					v.env = sustainLevel > 0 ? sustainLevel : 0x4000;
				}

				const s32 rightSample = enveloped;
				outL += applyVolume(rightSample, v.volumeLeft);
				outR += applyVolume(rightSample, v.volumeRight);

				// Advance sample index with 12-bit pitch fraction.
				v.frac += v.pitch;
				const u32 advance = v.frac >> 12;
				v.frac &= 0x0FFF;
				v.blockSampleIndex += advance;
			}
		}
		outL = applyVolume(outL, regs_[0x180 >> 1]);
		outR = applyVolume(outR, regs_[0x182 >> 1]);
		if (interrupts_) {
			static u32 irqCounter = 0;
			(void)irqCounter;
		}
		pending_.push_back(static_cast<s16>(std::clamp(outL, -32768, 32767)));
		pending_.push_back(static_cast<s16>(std::clamp(outR, -32768, 32767)));
		++mixedFrames_;
	}

	void Spu::step(u32 systemCycles) {
		if (pending_.size() > static_cast<size_t>(kSampleRate) * 4) {
			// Avoid unbounded growth if the host does not drain audio.
			pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(pending_.size() / 2));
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
