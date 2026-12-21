#pragma once
// Capcom Cx4 coprocessor used by Mega Man X2/X3 (LoROM, cartridge type $F3).
// The Cx4 is a memory-mapped command/register device at $6000-$7FFF in the
// system banks: 8 KiB of internal RAM, math/wireframe/sprite commands and a
// ROM reader that resolves 24-bit Cx4 pointers through the LoROM map.
#include "common/types.h"
#include <array>

namespace RetroRecomp::snes {

	class SnesBus;

	class SnesCx4 {
	public:
		friend class SnesMachine;
		static constexpr u32 kRamSize = 0x2000;

		void reset();

		// $6000-$7FFF (8 KiB), offset = address & 0x1FFF.
		u8 read(u32 offset) const;
		void write(u32 offset, u8 value, const SnesBus &bus);

		const std::array<u8, kRamSize> &ram() const {
			return ram_;
		}

	private:
		// 24-bit Cx4 ROM pointers use the LoROM linear layout
		// (bank << 15 | offset), matching Snes9x's C4GetMemPointer.
		static u32 romLinear(u32 addr);
		u8 romByte(const SnesBus &bus, u32 linear) const;

		u8 ramByte(int offset) const;
		void ramWrite(int offset, u8 value);
		u16 read16(int offset) const;
		void write16(int offset, u16 value);
		u32 read24(int offset) const;
		void write24(int offset, u32 value);

		void executeCommand(u8 command, const SnesBus &bus);

		// Math and wireframe helpers.
		void transformWireFrame();
		void transformWireFrame2();
		void calcWireFrame();
		void op0D();
		void op15();
		void op1F();

		// Sprite/command implementations.
		void convertOam(const SnesBus &bus);
		void doScaleRotate(int rowPadding);
		void drawLine(int32_t x1, int32_t y1, int16_t z1, int32_t x2, int32_t y2, int16_t z2, u8 color);
		void drawWireFrame(const SnesBus &bus);
		void transformLines();
		void bitPlaneWave();
		void spriteDisintegrate();
		void processSprites(const SnesBus &bus);
		void loadMemory(const SnesBus &bus);

		std::array<u8, kRamSize> ram_ {};

		// Cx4 working registers mirrored by the math/wireframe commands.
		int16_t wfxVal_ = 0, wfyVal_ = 0, wfzVal_ = 0;
		int16_t wfx2Val_ = 0, wfy2Val_ = 0, wfDist_ = 0, wfScale_ = 0;
		int16_t fxVal_ = 0, fyVal_ = 0, angleRes_ = 0, fDist_ = 0, fDistVal_ = 0;
	};

} // namespace RetroRecomp::snes
