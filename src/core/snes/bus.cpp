#include "core/snes/bus.h"
#include "core/snes/cx4.h"
#include "core/snes/dsp1.h"
#include "common/paths.h"
#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>
#include <windows.h>

namespace RetroRecomp::snes {
	namespace {

		inline constexpr u32 kWramSize = 128u * 1024u;

	} // namespace

	bool SnesBus::load(const SnesRom &rom) {
		if (rom.info.mapMode != SnesMapMode::LoRom && rom.info.mapMode != SnesMapMode::HiRom && rom.info.mapMode != SnesMapMode::ExHiRom) {
			return false;
		}
		rom_ = rom.data;
		hiRom_ = rom.info.mapMode == SnesMapMode::HiRom || rom.info.mapMode == SnesMapMode::ExHiRom;
		exHiRom_ = rom.info.mapMode == SnesMapMode::ExHiRom;
		fastRom_ = rom.info.fastRom;
		if (rom_.empty()) {
			return false;
		}
		resetStorage();
		std::vector<u8> previousSram = std::move(sram_);
		const bool previousDirty = sramDirty_;
		sram_.assign(rom.info.sramSize, 0);
		if (previousSram.size() == sram_.size() && !previousSram.empty()) {
			sram_ = std::move(previousSram);
			sramDirty_ = previousDirty;
		} else {
			sramDirty_ = false;
		}
		sdd1Enabled_ = rom.info.sdd1 && !hiRom_;
		sdd1_.attachRom(&rom_);
		sdd1_.setEnabled(sdd1Enabled_);
		sdd1_.reset();
		return true;
	}

	bool SnesBus::loadRaw(std::vector<u8> romData, bool hiRom, u32 sramSize) {
		if (romData.empty()) {
			return false;
		}
		rom_ = std::move(romData);
		hiRom_ = hiRom;
		exHiRom_ = false;
		fastRom_ = false;
		resetStorage();
		sram_.assign(sramSize, 0);
		sramDirty_ = false;
		sdd1Enabled_ = false;
		sdd1_.attachRom(&rom_);
		sdd1_.setEnabled(false);
		sdd1_.reset();
		return true;
	}

	void SnesBus::resetStorage() {
		wram_.assign(kWramSize, 0);
	}

	bool SnesBus::loadSramFile(const std::string &path) {
		if (sram_.empty()) {
			return false;
		}
		std::ifstream f(toWide(path), std::ios::binary | std::ios::ate);
		if (!f) {
			return false;
		}
		const auto size = f.tellg();
		if (size != static_cast<std::streamoff>(sram_.size())) {
			return false;
		}
		std::vector<u8> loaded(sram_.size());
		f.seekg(0);
		if (!f.read(reinterpret_cast<char*>(loaded.data()), static_cast<std::streamsize>(loaded.size()))) {
			return false;
		}
		sram_ = std::move(loaded);
		sramDirty_ = false;
		return true;
	}

	bool SnesBus::saveSramFile(const std::string &path) {
		if (sram_.empty()) {
			return false;
		}
		const auto parent = std::filesystem::path(toWide(path)).parent_path();
		if (!parent.empty()) {
			std::error_code ec;
			std::filesystem::create_directories(parent, ec);
		}
		const std::string temp = path + ".tmp";
		std::ofstream f(toWide(temp), std::ios::binary | std::ios::trunc);
		if (!f) {
			return false;
		}
		f.write(reinterpret_cast<const char*>(sram_.data()), static_cast<std::streamsize>(sram_.size()));
		f.flush();
		const bool writeOk = static_cast<bool>(f);
		f.close();
		if (!writeOk) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			return false;
		}
		sramDirty_ = false;
		return true;
	}

	void SnesBus::setSuperFx(bool enabled, bool gsu2) {
		superFx_ = enabled;
		superFxGsu2_ = enabled && gsu2;
		if (enabled) {
			gsuRam_.assign(kSnesGsuRamSize, 0);
		} else {
			gsuRam_.clear();
		}
	}

	u8 SnesBus::gsuRead(u32 addr) const {
		if (!superFx_ || gsuRam_.empty()) {
			return 0;
		}
		const u8 bank = static_cast<u8>((addr >> 16) & 0x7F);
		const u16 off = static_cast<u16>(addr & 0xFFFF);
		if (bank >= 0x70 && bank <= 0x73) {
			const u32 ramBank = static_cast<u32>(bank - 0x70) & 1u;
			return gsuRam_[(ramBank << 16) | off];
		}
		if (rom_.empty()) {
			return 0;
		}
		const u32 banks64 = std::min<u32>(
			std::max<u32>(1u, static_cast<u32>(rom_.size() / 0x10000u)), 0x20u
		);
		if (bank < 0x40) {
			const u32 b = static_cast<u32>(bank) % (banks64 * 2u);
			const u32 linear = (b << 15) | (off & 0x7FFFu);
			return linear < rom_.size() ? rom_[linear] : 0;
		}
		const u32 b = static_cast<u32>(bank) % banks64;
		const u32 linear = (b << 16) | off;
		return linear < rom_.size() ? rom_[linear] : 0;
	}

	void SnesBus::gsuWrite(u32 addr, u8 value) {
		if (!superFx_ || gsuRam_.empty()) {
			return;
		}
		const u8 bank = static_cast<u8>((addr >> 16) & 0x7F);
		const u16 off = static_cast<u16>(addr & 0xFFFF);
		if (bank >= 0x70 && bank <= 0x73) {
			const u32 ramBank = static_cast<u32>(bank - 0x70) & 1u;
			gsuRam_[(ramBank << 16) | off] = value;
		}
		// ROM and unmapped GSU addresses ignore writes.
	}

	bool SnesBus::dsp1Offset(u32 addr, u16 &offset) const {
		if (!dsp1_) {
			return false;
		}
		const u8 bank = static_cast<u8>((addr >> 16) & 0xFF);
		const u16 off = static_cast<u16>(addr & 0xFFFF);
		if (hiRom_) {
			// DSP-1 HiROM map: banks $00-$1F / $80-$9F, $6000-$7FFF.
			if ((bank <= 0x1F || (bank >= 0x80 && bank <= 0x9F)) && off >= 0x6000 && off <= 0x7FFF) {
				offset = off;
				return true;
			}
		} else if (rom_.size() > 0x100000u) {
			// DSP-1 large LoROM map: banks $60-$6F / $E0-$EF, $0000-$7FFF.
			if ((bank >= 0x60 && bank <= 0x6F) || (bank >= 0xE0 && bank <= 0xEF)) {
				offset = off;
				return true;
			}
		} else {
			// DSP-1 small LoROM map: banks $20-$3F / $A0-$BF, $8000-$FFFF.
			if (((bank >= 0x20 && bank <= 0x3F) || (bank >= 0xA0 && bank <= 0xBF)) && off >= 0x8000) {
				offset = off;
				return true;
			}
		}
		return false;
	}

	bool SnesBus::sramOffset(u32 addr, u32 &offset) const {
		if (sram_.empty()) {
			return false;
		}
		const u8 bank = static_cast<u8>(addr >> 16);
		const u16 off = static_cast<u16>(addr & 0xFFFF);
		if (hiRom_) {
			// HiROM/ExHiROM: SRAM at banks $20-$3F/$A0-$BF, $6000-$7FFF.
			const bool sramBank = (bank >= 0x20 && bank <= 0x3F) || (bank >= 0xA0 && bank <= 0xBF);
			if (sramBank && off >= 0x6000 && off < 0x8000) {
				offset = static_cast<u32>(off - 0x6000) % static_cast<u32>(sram_.size());
				return true;
			}
			return false;
		}
		// LoROM: SRAM at banks $70-$7D and $F0-$FF, $0000-$7FFF (bank $7E/$7F is
		// WRAM and is handled before this check).
		const bool lowRange = bank >= 0x70 && bank <= 0x7D;
		const bool highRange = bank >= 0xF0 && (bank & 0x7F) <= 0x7D;
		if ((lowRange || highRange) && off < 0x8000) {
			offset = static_cast<u32>(off) % static_cast<u32>(sram_.size());
			return true;
		}
		return false;
	}

	bool SnesBus::romOffset(u32 addr, u32 &offset) const {
		if (rom_.empty()) {
			return false;
		}
		const u8 bank = static_cast<u8>((addr >> 16) & 0xFF);
		const u16 off = static_cast<u16>(addr & 0xFFFF);
		if (bank == 0x7E || bank == 0x7F) {
			return false;
		}
		if (exHiRom_) {
			// ExHiROM file layout: 4 MiB fast HiROM (banks $C0-$FF) followed
			// by a 1-2 MiB slow HiROM region (banks $40-$7F, mirrored across
			// its actual size). Banks $00-$3F and $80-$BF mirror the upper
			// 32 KiB of the slow and fast regions respectively.
			const u32 fastSize = std::min<u32>(0x400000u, static_cast<u32>(rom_.size()));
			const u32 slowSize = rom_.size() > 0x400000u ? static_cast<u32>(rom_.size() - 0x400000u) : 0u;
			auto mirror = [](u32 size, u32 pos) -> u32 {
				return size == 0 ? 0 : (pos % size);
			};
			if (bank <= 0x3F) {
				if (off < 0x8000 || slowSize == 0) {
					return false;
				}
				offset = 0x400000u + mirror(slowSize, (static_cast<u32>(bank) << 16) | off);
				return true;
			}
			if (bank <= 0x7F) {
				if (slowSize == 0) {
					return false;
				}
				offset = 0x400000u + mirror(slowSize, (static_cast<u32>(bank - 0x40) << 16) | off);
				return true;
			}
			if (bank <= 0xBF) {
				if (off < 0x8000) {
					return false;
				}
				offset = mirror(fastSize, (static_cast<u32>(bank - 0x80) << 16) | off);
				return true;
			}
			offset = mirror(fastSize, (static_cast<u32>(bank - 0xC0) << 16) | off);
			return true;
		}
		if (sdd1Enabled_ && !hiRom_) {
			const bool systemBank = bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF);
			if (systemBank) {
				if (off < 0x8000) {
					return false;
				}
				offset = sdd1_.bankedOffset(addr);
				return true;
			}
			if (bank >= 0xC0) {
				offset = sdd1_.mmcOffset(addr);
				return true;
			}
			if (bank >= 0x60) {
				// Snes9x maps $60-$7F as linear HiROM-style banks for S-DD1
				// titles (used only as bulk data windows).
				offset = (((static_cast<u32>(bank) - 0x60u) << 16) | off) % static_cast<u32>(rom_.size());
				return true;
			}
		}

		u32 linear = 0;
		if (hiRom_) {
			const bool systemBank = bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF);
			// System banks expose ROM only from $8000; the lower half is
			// WRAM/IO/SRAM/expansion.
			if (systemBank && off < 0x8000) {
				return false;
			}
			linear = (static_cast<u32>(bank & 0x3F) << 16) | off;
		} else {
			const bool systemBank = bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF);
			if (systemBank) {
				if (off < 0x8000) {
					return false;
				}
				linear = (static_cast<u32>(bank & 0x7F) << 15) | (off & 0x7FFF);
			} else if (superFx_) {
				// Super FX cartridges expose linear 64 KiB ROM windows in
				// $40-$5F and (GSU-2) $C0-$FF; $60-$7F is not a ROM window.
				if (bank >= 0x40 && bank <= 0x5F) {
					linear = ((static_cast<u32>(bank) - 0x40u) << 16) | off;
				} else if (bank >= 0xC0 && (superFxGsu2_ || bank <= 0xDF)) {
					linear = ((static_cast<u32>(bank) - 0xC0u) << 16) | off;
				} else {
					return false;
				}
				if (linear >= rom_.size()) {
					linear %= static_cast<u32>(rom_.size());
				}
			} else {
				// Banks $40-$7D and $C0-$FF expose the 32 KiB LoROM blocks
				// mirrored across the 64 KiB bank.
				linear = (static_cast<u32>(bank & 0x7F) << 15) | (off & 0x7FFF);
			}
		}
		if (linear >= rom_.size()) {
			linear %= static_cast<u32>(rom_.size());
		}
		offset = linear;
		return true;
	}

	u8 SnesBus::readRom(u32 addr) const {
		u32 offset = 0;
		if (!romOffset(addr, offset)) {
			return 0xFF;
		}
		return rom_[offset];
	}

	u8 SnesBus::read(u32 addr) const {
		addr &= 0xFFFFFF;
		const u8 bank = static_cast<u8>(addr >> 16);
		const u16 off = static_cast<u16>(addr & 0xFFFF);

		u16 dspAddr = 0;
		if (dsp1Offset(addr, dspAddr)) {
			return dsp1_->read(dspAddr);
		}
		if (bank == 0x7E || bank == 0x7F) {
			return wram_[((static_cast<u32>(bank & 1)) << 16) | off];
		}
		const bool systemBank = bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF);
		if (systemBank) {
			if (off < 0x2000) {
				return wram_[off]; // WRAM mirror of the first 8 KiB
			}
			if (off < 0x6000) { // hardware registers
				if (sdd1Enabled_ && off >= 0x4800 && off < 0x4810) {
					const u8 value = sdd1_.readReg(off - 0x4800);
					if (ioObserver) {
						ioObserver(addr, value, false);
					}
					return value;
				}
				u8 value = 0;
				if (io_) {
					value = io_->read(addr);
				}
				if (ioObserver) {
					ioObserver(addr, value, false);
				}
				return value;
			}
			if (off < 0x8000) {
				if (superFx_) {
					return gsuRamRead(static_cast<u32>(off) - 0x6000u);
				}
				if (cx4_) {
					return cx4_->read(off);
				}
				u32 sramOff = 0;
				if (sramOffset(addr, sramOff)) {
					return sram_[sramOff];
				}
				if (!hiRom_) {
					return 0; // LoROM expansion area
				}
			}
		} else if (!hiRom_) {
			if (superFx_ && (bank == 0x70 || bank == 0x71)) {
				return gsuRamRead((static_cast<u32>(bank - 0x70) << 16) | off);
			}
			u32 sramOff = 0;
			if (sramOffset(addr, sramOff)) {
				return sram_[sramOff];
			}
		}

		if (sdd1Enabled_ && !hiRom_) {
			const bool systemBank2 = bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF);
			if (systemBank2 && off >= 0x8000) {
				return sdd1_.readBanked(addr);
			}
			if (bank >= 0xC0) {
				return sdd1_.readMcu(addr);
			}
		}
		u32 offset = 0;
		if (romOffset(addr, offset)) {
			return rom_[offset];
		}
		return 0xFF;
	}

	void SnesBus::write(u32 addr, u8 value) {
		addr &= 0xFFFFFF;
		const u8 bank = static_cast<u8>(addr >> 16);
		const u16 off = static_cast<u16>(addr & 0xFFFF);

		u16 dspAddr = 0;
		if (dsp1Offset(addr, dspAddr)) {
			dsp1_->write(dspAddr, value);
			return;
		}
		if (bank == 0x7E || bank == 0x7F) {
			wram_[((static_cast<u32>(bank & 1)) << 16) | off] = value;
			return;
		}
		const bool systemBank = bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF);
		if (systemBank) {
			if (off < 0x2000) {
				wram_[off] = value;
				return;
			}
			if (off < 0x6000) { // hardware registers
				if (sdd1Enabled_ && off >= 0x4800 && off < 0x4810) {
					sdd1_.writeReg(off - 0x4800, value);
					if (ioObserver) {
						ioObserver(addr, value, true);
					}
					return;
				}
				if (sdd1Enabled_ && off >= 0x4300 && off < 0x4380) {
					sdd1_.onDmaRegWrite(static_cast<u16>(off), value);
				}
				if (io_) {
					io_->write(addr, value);
				}
				if (ioObserver) {
					ioObserver(addr, value, true);
				}
				return;
			}
			if (off < 0x8000) {
				if (superFx_) {
					gsuRamWrite(static_cast<u32>(off) - 0x6000u, value);
					return;
				}
				if (cx4_) {
					cx4_->write(off, value, *this);
					return;
				}
				u32 sramOff = 0;
				if (sramOffset(addr, sramOff)) {
					sram_[sramOff] = value;
					sramDirty_ = true;
				}
				return;
			}
		} else if (!hiRom_) {
			if (superFx_ && (bank == 0x70 || bank == 0x71)) {
				gsuRamWrite((static_cast<u32>(bank - 0x70) << 16) | off, value);
				return;
			}
			u32 sramOff = 0;
			if (sramOffset(addr, sramOff)) {
				sram_[sramOff] = value;
				sramDirty_ = true;
				return;
			}
		}
		// ROM (and unmapped space) ignores writes: the ROM file is never modified.
	}

} // namespace RetroRecomp::snes
