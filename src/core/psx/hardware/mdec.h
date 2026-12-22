#pragma once
// PlayStation Macroblock Decoder (MDEC) baseline: command/control registers,
// input/output FIFOs, RLE block decoding, IDCT and RGB output packing for the
// 4-bit, 8-bit, 15-bit and 24-bit modes used by FMV/streaming games.
#include "core/psx/psx_types.h"

#include <array>
#include <deque>

namespace RetroRecomp::psx {
	struct PsxStateIo;
}

namespace RetroRecomp::psx::mdec {

	class Mdec {
		friend struct ::RetroRecomp::psx::PsxStateIo;

	public:
		Mdec();

		void reset();

		// MDEC0 (offset 0): command/parameter write or decoded data read.
		// MDEC1 (offset 4): control write or status read.
		u32 readRegister(u32 offset);
		void writeRegister(u32 offset, u32 value);

		// DMA0 (MDECin) word write and DMA1 (MDECout) word read.
		void dmaWrite(u32 word);
		u32 dmaRead();

		u32 status() const {
			return m_status;
		}
		bool dataOutEmpty() const {
			return m_outFifo.empty();
		}
		u32 outputWordCount() const {
			return static_cast<u32>(m_outFifo.size());
		}
		// DMA request lines used by the DMA controller's request slices.
		bool dataInRequest() const {
			return m_enableDmaIn && m_state != State::Idle && m_remainingHalfwords > 0;
		}
		bool dataOutRequest() const {
			return m_enableDmaOut && !m_outFifo.empty();
		}

	private:
		enum class State : u8 {
			Idle,
			DecodeMacroblock,
			SetQuantTable,
			SetScaleTable,
			NoCommand,
		};

		void writeCommandRegister(u32 value);
		void execute();
		void decodeBlockHalfword(u16 value);
		void finishBlock();
		void finishMacroblock();
		void emitOutput();
		void updateStatus();
		void controlWrite(u32 value);
		bool isMono() const {
			return m_outputDepth <= 1;
		}
		u32 currentBlockStatus() const;
		static s32 signExtend10(u16 value);

	private:
		State m_state = State::Idle;
		u32 m_status = 0x80040000u;

		bool m_enableDmaIn = false;
		bool m_enableDmaOut = false;

		std::deque<u16> m_inFifo;
		std::deque<u32> m_outFifo;

		std::array<u8, 64> m_quantY {};
		std::array<u8, 64> m_quantUv {};
		std::array<s16, 64> m_scaleTable {};

		// Colored macroblock blocks: 0=Cr, 1=Cb, 2=Y1, 3=Y2, 4=Y3, 5=Y4.
		// Monochrome macroblocks use block 0 as Y.
		std::array<std::array<s16, 64>, 6> m_blocks {};
		u32 m_currentBlock = 0;
		u32 m_currentCoefficient = 64;
		u32 m_qScale = 0;
		u32 m_remainingHalfwords = 0;

		u8 m_outputDepth = 0;
		bool m_outputSigned = false;
		bool m_outputBit15 = false;

		std::array<u32, 256> m_blockRgb {};
	};

} // namespace RetroRecomp::psx::mdec
