#include "core/mastersystem/hardware/bus.h"

namespace RetroRecomp::mastersystem {

	void SmsBus::reset() {
		ram_.fill(0);
		cartRam_.fill(0);
		cartRamDirty_ = false;
		// 315-5235 mapper power-up values: FFFC=00, FFFD=00, FFFE=01, FFFF=02.
		mapper_ = { 0x00, 0x00, 0x01, 0x02 };
		mapperShadow_.fill(0xFF);
		ioControl_ = 0xAB;
		pad_ = { 0xFFFF, 0xFFFF };
		codemasters_ = rom_.info().codemasters && rom_.info().romSize > 48u * 1024u;
		// A mapper is present for ROMs larger than 48 KiB; smaller cartridges
		// leave $FFFC-$FFFF as plain RAM.
		mapperPresent_ = rom_.info().romSize > 48u * 1024u;
		if (codemasters_) {
			// Codemasters mapper powers up with banks 0, 1, 0.
			mapper_[1] = 0x00;
			mapper_[2] = 0x01;
			mapper_[3] = 0x00;
		}
	}

	u32 SmsBus::romBank(u8 bank) const {
		if (rom_.data().empty()) {
			return 0;
		}
		const u32 banks = (static_cast<u32>(rom_.data().size()) + 0x3FFFu) / 0x4000u;
		if (banks == 0) {
			return 0;
		}
		return static_cast<u32>(bank) % banks;
	}

	u8 SmsBus::readCartridge(u32 address) const {
		if (rom_.data().empty()) {
			return 0xFF;
		}
		if (codemasters_) {
			// Codemasters mapper: writes to the base of each 16 KiB slot select
			// that slot's bank (no first-1 KiB vector protection).
			const u32 slot = address >> 14;
			const u8 bank = mapper_[1 + (slot > 2 ? 2 : slot)];
			const u32 offset = static_cast<u32>(romBank(bank)) * 0x4000u + (address & 0x3FFFu);
			return rom_.data()[offset % rom_.data().size()];
		}

		if (address < 0x400) {
			// The interrupt vectors in the first 1 KiB are always bank 0.
			return rom_.data()[address % rom_.data().size()];
		}
		const u8 shift = mapperPresent_ ? static_cast<u8>(0x20u - (mapper_[0] & 0x03u) * 8u) : 0u;
		const u8 shiftApplied = (mapper_[0] & 0x03u) ? shift : 0u;
		if (address < 0x4000) {
			const u32 offset = static_cast<u32>(romBank(static_cast<u8>(mapper_[1] + shiftApplied))) * 0x4000u + (address - 0x400) + 0x400u;
			return rom_.data()[offset % rom_.data().size()];
		}
		if (address < 0x8000) {
			const u32 offset = static_cast<u32>(romBank(static_cast<u8>(mapper_[2] + shiftApplied))) * 0x4000u + (address - 0x4000u);
			return rom_.data()[offset % rom_.data().size()];
		}
		if ((mapper_[0] & 0x08) != 0) {
			const u32 ramBank = (mapper_[0] & 0x04) ? 0x4000u : 0x0000u;
			return cartRam_[(ramBank + (address - 0x8000u)) % kCartRamSize];
		}
		const u32 offset = static_cast<u32>(romBank(static_cast<u8>(mapper_[3] + shiftApplied))) * 0x4000u + (address - 0x8000u);
		return rom_.data()[offset % rom_.data().size()];
	}

	u8 SmsBus::read(u16 address) {
		const u32 addr = address;
		if (addr < 0xC000) {
			return readCartridge(addr);
		}
		if (addr >= 0xFFFC && mapperPresent_) {
			// Mapper registers overlap raw RAM: reads return the RAM mirror.
			return ram_[addr & (kWorkRamSize - 1)];
		}
		// Work RAM at $C000-$DFFF, mirrored through $E000-$FFFF.
		if ((mapper_[0] & 0x10) != 0) {
			// Cartridge RAM may take over the $C000-$FFFF window when bit 4 is
			// set; port $3E should normally disable on-board RAM in that case.
			return cartRam_[addr & (kCartRamSize - 1)];
		}
		return ram_[addr & (kWorkRamSize - 1)];
	}

	void SmsBus::writeMapper(u32 index, u8 value) {
		if (index >= mapper_.size()) {
			return;
		}
		mapperShadow_[index] = value;
		if (!mapperPresent_) {
			return;
		}
		if (index == 0) {
			if ((value & 0x03) != (mapper_[0] & 0x03)) {
				// Bank shift bits changed: apply the shift to all three slots
				// once a slot register is written again. Keep the raw registers
				// and shift at mapping time instead.
			}
			mapper_[0] = value;
		} else {
			mapper_[index] = value;
		}
	}

	void SmsBus::write(u16 address, u8 value) {
		const u32 addr = address;
		if (addr < 0xC000) {
			if (addr < 0x8000) {
				if (codemasters_) {
					// Writes anywhere in a slot select that slot's bank.
					writeMapper(addr < 0x4000 ? 1u : 2u, value);
				}
				return;
			}
			if (codemasters_) {
				writeMapper(3, value);
			}
			if ((mapper_[0] & 0x08) != 0) {
				const u32 ramBank = (mapper_[0] & 0x04) ? 0x4000u : 0x0000u;
				cartRam_[(ramBank + (addr - 0x8000u)) % kCartRamSize] = value;
				cartRamDirty_ = true;
			}
			return;
		}

		ram_[addr & (kWorkRamSize - 1)] = value;
		if (addr >= 0xFFFC) {
			writeMapper(addr - 0xFFFC, value);
		}
	}

	u8 SmsBus::readPad(int player) const {
		const u16 pressed = static_cast<u16>(~pad_[player & 1]);
		u8 value = 0xFF;
		if (pressed & (1u << ButtonUp)) {
			value &= static_cast<u8>(~0x01);
		}
		if (pressed & (1u << ButtonDown)) {
			value &= static_cast<u8>(~0x02);
		}
		if (pressed & (1u << ButtonLeft)) {
			value &= static_cast<u8>(~0x04);
		}
		if (pressed & (1u << ButtonRight)) {
			value &= static_cast<u8>(~0x08);
		}
		if (pressed & (1u << Button1)) {
			value &= static_cast<u8>(~0x10);
		}
		if (pressed & (1u << Button2)) {
			value &= static_cast<u8>(~0x20);
		}
		return value;
	}

	u8 SmsBus::in(u16 port) {
		const u16 p = static_cast<u16>(port & 0xFF);
		switch (p & 0xC0) {
			case 0x00:
				if ((p & 0x3F) == 0x3F) {
					return readPad(0);
				}
				return 0xFF;
			case 0x40:
				// $40-$7F read back the VDP beam counters: even = V, odd = H.
				// Writes to the same range go to the SN76489 PSG.
				return (p & 0x01) ? vdp_.hCounter() : vdp_.vCounter();
			case 0x80:
				if (p & 0x01) {
					return vdp_.readControl();
				}
				return vdp_.readData();
			default:
				if ((p & 0x1F) == 0x1C) {
					return readPad(0);
				}
				if ((p & 0x1F) == 0x1D) {
					return readPad(1);
				}
				return 0xFF;
		}
	}

	void SmsBus::out(u16 port, u8 value) {
		const u16 p = static_cast<u16>(port & 0xFF);
		switch (p & 0xC0) {
			case 0x00:
				if ((p & 0x3F) == 0x3E) {
					// Memory control: on a cartridge-only boot the BIOS is not
					// present, so the cartridge and work RAM stay enabled.
					ioControl_ = value;
				}
				return;
			case 0x40:
				psg_.write(value);
				return;
			case 0x80:
				if (p & 0x01) {
					vdp_.writeControl(value);
				} else {
					vdp_.writeData(value);
				}
				return;
			default:
				return;
		}
	}

	void SmsBus::setButton(int player, u8 button, bool pressed) {
		if ((player & 1) != player || button >= ButtonCount) {
			return;
		}
		const u16 bit = static_cast<u16>(1u << button);
		if (pressed) {
			pad_[player] = static_cast<u16>(pad_[player] & ~bit);
		} else {
			pad_[player] = static_cast<u16>(pad_[player] | bit);
		}
	}

} // namespace RetroRecomp::mastersystem
