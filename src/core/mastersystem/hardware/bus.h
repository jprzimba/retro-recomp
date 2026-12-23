#pragma once
// Master System bus: 64 KiB Z80 address space (cartridge ROM/RAM through the
// Sega mapper, 8 KiB work RAM mirrored at C000-FFFF) plus the VDP, PSG and
// controller ports.
//
// I/O decoding follows the SMS partial address decoding: A7-A6 select the
// device group and A5-A0 select the register, so the ports mirror through the
// 256-byte I/O space.
#include "core/mastersystem/cpu/z80_bus.h"
#include "core/mastersystem/hardware/vdp.h"
#include "core/mastersystem/rom.h"
#include "core/mastersystem/sound/psg.h"

#include <array>

namespace RetroRecomp::mastersystem {

	struct SmsStateIo;

	class SmsBus : public Z80Bus {
	public:
		friend struct SmsStateIo;

		static constexpr u32 kWorkRamSize = 0x2000;
		static constexpr u32 kCartRamSize = 0x8000;

		// Digital pad button bits (bit index in a pressed mask).
		enum Button : u8 {
			ButtonUp = 0,
			ButtonDown,
			ButtonLeft,
			ButtonRight,
			Button1,
			Button2,
			ButtonCount,
		};

		SmsBus(SmsRom &rom, SmsVdp &vdp, SmsPsg &psg) :
			rom_(rom),
			vdp_(vdp),
			psg_(psg) { }

		void reset();

		u8 read(u16 address) override;
		void write(u16 address, u8 value) override;
		u8 in(u16 port) override;
		void out(u16 port, u8 value) override;

		void setButton(int player, u8 button, bool pressed);
		u16 padState(int player) const {
			return pad_[player & 1];
		}

		// Cartridge RAM (battery-backed on real hardware when present).
		u8* cartRam() {
			return cartRam_.data();
		}
		u32 cartRamSize() const {
			return kCartRamSize;
		}
		bool cartRamDirty() const {
			return cartRamDirty_;
		}
		void clearCartRamDirty() {
			cartRamDirty_ = false;
		}
		bool cartRamEnabled() const {
			return (mapper_[0] & 0x08) != 0;
		}

		const std::array<u8, kWorkRamSize> &workRam() const {
			return ram_;
		}
		const std::array<u8, 4> &mapperRegisters() const {
			return mapper_;
		}
		u8 ioControl() const {
			return ioControl_;
		}
		bool usingCodemastersMapper() const {
			return codemasters_;
		}

	private:
		u32 romBank(u8 bank) const;
		u8 readCartridge(u32 address) const;
		void writeMapper(u32 index, u8 value);
		u8 readPad(int player) const;

	private:
		SmsRom &rom_;
		SmsVdp &vdp_;
		SmsPsg &psg_;

		std::array<u8, kWorkRamSize> ram_ {};
		std::array<u8, kCartRamSize> cartRam_ {};
		bool cartRamDirty_ = false;

		// $FFFC-$FFFF: control (RAM/bank shift), ROM bank slot 0/1/2.
		std::array<u8, 4> mapper_ { { 0x00, 0x00, 0x01, 0x02 } };
		bool mapperPresent_ = false;
		bool codemasters_ = false;
		// Shadow copy of the last value written to each mapper address, since
		// the registers overlap mirrored RAM and reads return the RAM copy.
		std::array<u8, 4> mapperShadow_ {};

		u8 ioControl_ = 0xAB;

		// Active-low controller state: pressed buttons clear their bit.
		std::array<u16, 2> pad_ { { 0xFFFF, 0xFFFF } };
	};

} // namespace RetroRecomp::mastersystem
