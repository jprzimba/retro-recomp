#include "core/psx/hardware/mdec.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace RetroRecomp::psx::mdec {

	namespace {

		// Standard MDEC(3) scale table: scalefactor * sqrt(2) in 14-bit fixed
		// point, in frequency-row/spatial-column order.
		constexpr std::array<s16, 64> kStandardScaleTable = {
			23170,
			23170,
			23170,
			23170,
			23170,
			23170,
			23170,
			23170,
			32138,
			27245,
			18204,
			6392,
			-6393,
			-18205,
			-27246,
			-32139,
			30273,
			12539,
			-12540,
			-30274,
			-30274,
			-12540,
			12539,
			30273,
			27245,
			-6393,
			-32139,
			-18205,
			18204,
			32138,
			6392,
			-27246,
			23170,
			-23171,
			-23171,
			23170,
			23170,
			-23171,
			-23171,
			23170,
			18204,
			-32139,
			6392,
			27245,
			-27246,
			-6393,
			32138,
			-18205,
			12539,
			-30274,
			30273,
			-12540,
			-12540,
			30273,
			-30274,
			12539,
			6392,
			-18205,
			27245,
			-32139,
			32138,
			-27246,
			18204,
			-6393,
		};

		// Zigzag scan index -> raster index in the 8x8 block.
		constexpr std::array<u8, 64> kZagZig = {
			0,
			1,
			8,
			16,
			9,
			2,
			3,
			10,
			17,
			24,
			32,
			25,
			18,
			11,
			4,
			5,
			12,
			19,
			26,
			33,
			40,
			48,
			41,
			34,
			27,
			20,
			13,
			6,
			7,
			14,
			21,
			28,
			35,
			42,
			49,
			56,
			57,
			50,
			43,
			36,
			29,
			22,
			15,
			23,
			30,
			37,
			44,
			51,
			58,
			59,
			52,
			45,
			38,
			31,
			39,
			46,
			53,
			60,
			61,
			54,
			47,
			55,
			62,
			63,
		};

		int clampPixel(double value) {
			const int rounded = static_cast<int>(std::lround(value));
			return std::clamp(rounded, -128, 127);
		}

		int idctPixel(s64 sum) {
			// The hardware accumulates in a wide fixed-point matrix product and
			// keeps the signed 9-bit result before saturating to signed 8-bit.
			s64 fixed = (sum >> 32) + ((sum >> 31) & 1);
			s32 value = static_cast<s32>(fixed & 0x1FF);
			if (value & 0x100) {
				value -= 0x200;
			}
			return std::clamp(value, -128, 127);
		}

	} // namespace

	Mdec::Mdec() {
		reset();
	}

	void Mdec::reset() {
		m_state = State::Idle;
		m_status = 0x80040000u;
		m_enableDmaIn = false;
		m_enableDmaOut = false;
		m_inFifo.clear();
		m_outFifo.clear();
		m_quantY.fill(0);
		m_quantUv.fill(0);
		// The IDCT matrix consumes the scale table transposed:
		// scale_table[y * 8 + x] = input[x * 8 + y].
		for (u32 y = 0; y < 8; ++y) {
			for (u32 x = 0; x < 8; ++x) {
				m_scaleTable[y * 8 + x] = kStandardScaleTable[x * 8 + y];
			}
		}
		for (auto &block : m_blocks) {
			block.fill(0);
		}
		m_currentBlock = 0;
		m_currentCoefficient = 64;
		m_qScale = 0;
		m_remainingHalfwords = 0;
		m_outputDepth = 0;
		m_outputSigned = false;
		m_outputBit15 = false;
		m_blockRgb.fill(0);
	}

	s32 Mdec::signExtend10(u16 value) {
		const s32 v = static_cast<s32>(value & 0x3FFu);
		return (v & 0x200) ? (v - 0x400) : v;
	}

	u32 Mdec::readRegister(u32 offset) {
		switch (offset) {
			case 0:
				if (m_outFifo.empty()) {
					return 0xFFFFFFFFu;
				} else {
					const u32 value = m_outFifo.front();
					m_outFifo.pop_front();
					updateStatus();
					return value;
				}
			case 4:
				updateStatus();
				return m_status;
			default:
				return 0;
		}
	}

	void Mdec::writeRegister(u32 offset, u32 value) {
		switch (offset) {
			case 0:
				writeCommandRegister(value);
				break;
			case 4:
				controlWrite(value);
				break;
			default:
				break;
		}
	}

	void Mdec::controlWrite(u32 value) {
		if (value & 0x80000000u) {
			reset();
			// Reset also clears the DMA-enable bits; bit30/29 in the same write
			// are still applied because software often writes reset+enable.
		}
		m_enableDmaIn = (value & 0x40000000u) != 0;
		m_enableDmaOut = (value & 0x20000000u) != 0;
		updateStatus();
	}

	void Mdec::writeCommandRegister(u32 value) {
		// The MDEC input is a halfword FIFO: each 32-bit write contributes two
		// little-endian halfwords (low half first).
		m_inFifo.push_back(static_cast<u16>(value & 0xFFFFu));
		m_inFifo.push_back(static_cast<u16>((value >> 16) & 0xFFFFu));
		execute();
	}

	void Mdec::dmaWrite(u32 word) {
		writeCommandRegister(word);
	}

	u32 Mdec::dmaRead() {
		return readRegister(0);
	}

	u32 Mdec::currentBlockStatus() const {
		if (isMono()) {
			return 4; // mono always reports Y (4)
		}
		return (m_currentBlock + 4) % 6; // 0=Cr->4, 1=Cb->5, 2..5=Y1..Y4->0..3
	}

	void Mdec::updateStatus() {
		u32 status = 0;
		if (m_outFifo.empty()) {
			status |= 0x80000000u; // data-out FIFO empty
		}
		if (m_inFifo.size() >= 1024) {
			status |= 0x40000000u; // data-in FIFO full
		}
		const bool busy = m_state != State::Idle;
		if (busy) {
			status |= 0x20000000u; // command busy
		}
		if (dataInRequest()) {
			status |= 0x10000000u; // data-in request
		}
		if (dataOutRequest()) {
			status |= 0x08000000u; // data-out request
		}
		status |= static_cast<u32>(m_outputDepth & 3u) << 25;
		if (m_outputSigned) {
			status |= 1u << 24;
		}
		if (m_outputBit15) {
			status |= 1u << 23;
		}
		status |= (currentBlockStatus() & 7u) << 16;
		if (busy && m_remainingHalfwords > 0) {
			const u32 wordsRemaining = m_remainingHalfwords / 2;
			status |= (wordsRemaining > 0 ? (wordsRemaining - 1) : 0) & 0xFFFFu;
		}
		m_status = status;
	}

	void Mdec::execute() {
		for (;;) {
			switch (m_state) {
				case State::Idle: {
					if (m_inFifo.size() < 2) {
						updateStatus();
						return;
					}
					const u16 lo = m_inFifo.front();
					m_inFifo.pop_front();
					const u16 hi = m_inFifo.front();
					m_inFifo.pop_front();
					const u32 commandWord = static_cast<u32>(lo) | (static_cast<u32>(hi) << 16);
					const u32 command = (commandWord >> 29) & 7u;
					const u32 parameterWords = commandWord & 0xFFFFu;

					m_outputDepth = static_cast<u8>((commandWord >> 27) & 3u);
					m_outputSigned = ((commandWord >> 26) & 1u) != 0;
					m_outputBit15 = ((commandWord >> 25) & 1u) != 0;

					switch (command) {
						case 1: // Decode macroblock(s)
							m_currentBlock = 0;
							m_currentCoefficient = 64;
							m_remainingHalfwords = parameterWords * 2;
							for (auto &block : m_blocks) {
								block.fill(0);
							}
							if (m_remainingHalfwords == 0) {
								m_state = State::Idle;
							} else {
								m_state = State::DecodeMacroblock;
							}
							break;
						case 2: // Set quantization table(s)
							m_remainingHalfwords = (16u + ((commandWord & 1u) ? 16u : 0u)) * 2u;
							m_state = State::SetQuantTable;
							break;
						case 3: // Set scale table
							m_remainingHalfwords = 32u * 2u;
							m_state = State::SetScaleTable;
							break;
						default: // No function / invalid commands consume parameters
							m_remainingHalfwords = parameterWords * 2u;
							m_state = m_remainingHalfwords > 0 ? State::NoCommand : State::Idle;
							break;
					}
					continue;
				}

				case State::NoCommand: {
					if (m_remainingHalfwords == 0) {
						m_state = State::Idle;
						continue;
					}
					if (m_inFifo.empty()) {
						updateStatus();
						return;
					}
					const u32 consume = std::min<u32>(m_remainingHalfwords, static_cast<u32>(m_inFifo.size()));
					for (u32 i = 0; i < consume; ++i) {
						m_inFifo.pop_front();
					}
					m_remainingHalfwords -= consume;
					if (m_remainingHalfwords == 0) {
						m_state = State::Idle;
					}
					continue;
				}

				case State::SetQuantTable: {
					if (m_inFifo.size() < m_remainingHalfwords) {
						updateStatus();
						return;
					}
					const u32 halfwords = m_remainingHalfwords;
					u32 byteIndex = 0;
					auto* targetY = reinterpret_cast<u8*>(m_quantY.data());
					const bool hasColor = halfwords >= 64;
					u32 readHalfwords = 0;
					for (; readHalfwords < 32; ++readHalfwords) {
						const u16 h = m_inFifo.front();
						m_inFifo.pop_front();
						targetY[byteIndex++] = static_cast<u8>(h & 0xFFu);
						if (byteIndex < 64) {
							targetY[byteIndex++] = static_cast<u8>((h >> 8) & 0xFFu);
						}
					}
					if (byteIndex < 64) {
						targetY[byteIndex] = static_cast<u8>(0);
					}
					if (hasColor) {
						auto* targetUv = reinterpret_cast<u8*>(m_quantUv.data());
						byteIndex = 0;
						for (u32 i = 0; i < 32; ++i) {
							const u16 h = m_inFifo.front();
							m_inFifo.pop_front();
							targetUv[byteIndex++] = static_cast<u8>(h & 0xFFu);
							if (byteIndex < 64) {
								targetUv[byteIndex++] = static_cast<u8>((h >> 8) & 0xFFu);
							}
						}
						if (byteIndex < 64) {
							targetUv[byteIndex] = static_cast<u8>(0);
						}
					}
					m_remainingHalfwords = 0;
					m_state = State::Idle;
					continue;
				}

				case State::SetScaleTable: {
					if (m_inFifo.size() < m_remainingHalfwords) {
						updateStatus();
						return;
					}
					std::array<s16, 64> values {};
					for (u32 i = 0; i < 64; ++i) {
						values[i] = static_cast<s16>(m_inFifo.front());
						m_inFifo.pop_front();
					}
					for (u32 y = 0; y < 8; ++y) {
						for (u32 x = 0; x < 8; ++x) {
							m_scaleTable[y * 8 + x] = values[x * 8 + y];
						}
					}
					m_remainingHalfwords = 0;
					m_state = State::Idle;
					continue;
				}

				case State::DecodeMacroblock: {
					if (m_remainingHalfwords == 0) {
						// A well-formed command ends on a block boundary.
						if (m_currentBlock != 0 || m_currentCoefficient != 64) {
							m_currentBlock = 0;
							m_currentCoefficient = 64;
							for (auto &block : m_blocks) {
								block.fill(0);
							}
						}
						m_state = State::Idle;
						continue;
					}
					if (m_inFifo.empty()) {
						updateStatus();
						return;
					}
					const u16 halfword = m_inFifo.front();
					m_inFifo.pop_front();
					--m_remainingHalfwords;
					decodeBlockHalfword(halfword);
					continue;
				}
			}
		}
	}

	void Mdec::decodeBlockHalfword(u16 value) {
		const u32 blockCount = isMono() ? 1u : 6u;
		auto &block = m_blocks[std::min<u32>(m_currentBlock, blockCount - 1)];
		const auto &quant = (isMono() || m_currentBlock >= 2) ? m_quantY : m_quantUv;

		if (m_currentCoefficient == 64) {
			// Searching for the start of the next block; FE00 is padding.
			if (value == 0xFE00u) {
				return;
			}
			block.fill(0);
			m_currentCoefficient = 0;
			m_qScale = (value >> 10) & 0x3Fu;
			const s32 sv = signExtend10(value);
			s32 decoded = (m_qScale == 0) ? sv * 2 : sv * static_cast<s32>(quant[0]);
			decoded = std::clamp(decoded, -0x400, 0x3FF);
			if (m_qScale > 0) {
				block[kZagZig[0]] = static_cast<s16>(decoded);
			} else {
				block[0] = static_cast<s16>(decoded);
			}
			return;
		}

		m_currentCoefficient += ((value >> 10) & 0x3Fu) + 1u;
		if (m_currentCoefficient < 64) {
			const s32 sv = signExtend10(value);
			s32 decoded;
			if (m_qScale == 0) {
				decoded = sv * 2;
			} else {
				decoded = (sv * static_cast<s32>(quant[m_currentCoefficient]) * static_cast<s32>(m_qScale) + 4) / 8;
			}
			decoded = std::clamp(decoded, -0x400, 0x3FF);
			if (m_qScale > 0) {
				block[kZagZig[m_currentCoefficient]] = static_cast<s16>(decoded);
			} else {
				block[m_currentCoefficient] = static_cast<s16>(decoded);
			}
		}

		if (m_currentCoefficient >= 63) {
			finishBlock();
		}
	}

	void Mdec::finishBlock() {
		// Two-pass IDCT using the hardware scale table and its column-major
		// placement through the block matrix.
		const u32 blockCount = isMono() ? 1u : 6u;
		auto &block = m_blocks[std::min<u32>(m_currentBlock, blockCount - 1)];
		std::array<s64, 64> tmp {};
		for (u32 x = 0; x < 8; ++x) {
			for (u32 y = 0; y < 8; ++y) {
				s64 sum = 0;
				for (u32 u = 0; u < 8; ++u) {
					sum += static_cast<s64>(block[u * 8 + x]) * static_cast<s64>(m_scaleTable[y * 8 + u]);
				}
				tmp[x + y * 8] = sum;
			}
		}
		std::array<s16, 64> result {};
		for (u32 x = 0; x < 8; ++x) {
			for (u32 y = 0; y < 8; ++y) {
				s64 sum = 0;
				for (u32 u = 0; u < 8; ++u) {
					sum += tmp[u + y * 8] * static_cast<s64>(m_scaleTable[x * 8 + u]);
				}
				result[x + y * 8] = static_cast<s16>(idctPixel(sum));
			}
		}
		block = result;
		m_currentCoefficient = 64;

		++m_currentBlock;
		if (m_currentBlock >= blockCount) {
			m_currentBlock = 0;
			emitOutput();
		}
	}

	void Mdec::emitOutput() {
		const u32 unsignedOffset = m_outputSigned ? 0u : 128u;

		if (isMono()) {
			const auto &yBlock = m_blocks[0];
			for (u32 i = 0; i < 64; ++i) {
				const int y = std::clamp(static_cast<int>(yBlock[i]), -128, 127) + static_cast<int>(unsignedOffset);
				m_blockRgb[i] = static_cast<u32>(y & 0xFF);
			}
			if (m_outputDepth == 1) { // 8-bit mono: 64 bytes = 16 words
				for (u32 i = 0; i < 64; i += 4) {
					const u32 word = (m_blockRgb[i] & 0xFFu) | ((m_blockRgb[i + 1] & 0xFFu) << 8) | ((m_blockRgb[i + 2] & 0xFFu) << 16) | ((m_blockRgb[i + 3] & 0xFFu) << 24);
					m_outFifo.push_back(word);
				}
			} else { // 4-bit mono: 64 nibbles = 8 words, low nibble first
				for (u32 i = 0; i < 64; i += 8) {
					u32 word = 0;
					for (u32 j = 0; j < 8; ++j) {
						const u32 nibble = (m_blockRgb[i + j] >> 4) & 0xFu;
						word |= nibble << (j * 4);
					}
					m_outFifo.push_back(word);
				}
			}
		} else {
			const auto &crBlock = m_blocks[0];
			const auto &cbBlock = m_blocks[1];
			for (u32 quadrant = 0; quadrant < 4; ++quadrant) {
				const u32 qx = (quadrant & 1u) * 8u;
				const u32 qy = (quadrant >> 1u) * 8u;
				const auto &yBlock = m_blocks[2 + quadrant];
				for (u32 ly = 0; ly < 8; ++ly) {
					for (u32 lx = 0; lx < 8; ++lx) {
						const u32 x = qx + lx;
						const u32 y = qy + ly;
						const u32 cx = x / 2;
						const u32 cy = y / 2;
						const double cr = static_cast<double>(crBlock[cy * 8 + cx]);
						const double cb = static_cast<double>(cbBlock[cy * 8 + cx]);
						const double yy = static_cast<double>(yBlock[ly * 8 + lx]);

						int r = clampPixel(yy + 1.402 * cr);
						int g = clampPixel(yy - 0.3437 * cb - 0.7143 * cr);
						int b = clampPixel(yy + 1.772 * cb);
						r += static_cast<int>(unsignedOffset);
						g += static_cast<int>(unsignedOffset);
						b += static_cast<int>(unsignedOffset);
						const u32 rgb = static_cast<u32>(r & 0xFF) | (static_cast<u32>(g & 0xFF) << 8) | (static_cast<u32>(b & 0xFF) << 16);
						m_blockRgb[y * 16 + x] = rgb;
					}
				}
			}

			if (m_outputDepth == 2) { // 24-bit: 3 bytes per pixel, 192 words
				u32 word = 0;
				u32 shift = 0;
				for (u32 i = 0; i < 256; ++i) {
					const u32 rgb = m_blockRgb[i];
					for (u32 byteIndex = 0; byteIndex < 3; ++byteIndex) {
						word |= ((rgb >> (byteIndex * 8)) & 0xFFu) << shift;
						shift += 8;
						if (shift == 32) {
							m_outFifo.push_back(word);
							word = 0;
							shift = 0;
						}
					}
				}
			} else { // 15-bit: two pixels per word, low halfword first
				const u32 bit15 = m_outputBit15 ? 0x8000u : 0u;
				for (u32 i = 0; i < 256; i += 2) {
					auto convert = [&](u32 rgb) -> u32 {
						const u32 r8 = rgb & 0xFFu;
						const u32 g8 = (rgb >> 8) & 0xFFu;
						const u32 b8 = (rgb >> 16) & 0xFFu;
						const u32 r5 = std::min<u32>((r8 + 4u) >> 3, 31u);
						const u32 g5 = std::min<u32>((g8 + 4u) >> 3, 31u);
						const u32 b5 = std::min<u32>((b8 + 4u) >> 3, 31u);
						return r5 | (g5 << 5) | (b5 << 10) | bit15;
					};
					const u32 lo = convert(m_blockRgb[i]);
					const u32 hi = convert(m_blockRgb[i + 1]);
					m_outFifo.push_back(lo | (hi << 16));
				}
			}
		}

		// Output FIFO availability affects the status register immediately.
		updateStatus();
	}

} // namespace RetroRecomp::psx::mdec
