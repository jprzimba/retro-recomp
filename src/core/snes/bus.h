#pragma once
// SNES system memory map: LoROM/HiROM/ExHiROM ROM mapping, 128 KiB WRAM and
// cartridge SRAM (128 KiB, mirrored per the header size).
//
// Hardware registers (PPU $2100-$213F, APU/multiply $2140-$2183, CPU/DMA
// $4200-$437F, joypad $4016-$4017 and the $2000-$5FFF mirrors) are not
// modelled yet: reads return 0 and writes are ignored. The PPU/APU/DMA
// hardware model will replace those two hooks (docs/SNES.md). This bus is
// the memory layer the 65C816 frontend, analyzer and future JIT helpers all
// address through.
#include "common/types.h"
#include "core/snes/rom.h"
#include "core/snes/sdd1.h"
#include <algorithm>
#include <functional>
#include <vector>

namespace RetroRecomp::snes {

	inline constexpr u32 kSnesGsuRamSize = 128u * 1024u;

	class SnesCx4;
	class SnesDsp1;

	// S-DD1 MMC/mirror-controlled banks can map different ROM pages as
	// $4804-$4807 change at runtime. Native blocks keyed only by PC must not be
	// persisted/preloaded from those windows ($20-$3F, $A0-$BF, $C0-$FF);
	// bank $00-$1F, $40-$7F and $80-$9F have stable S-DD1 mappings.
	[[nodiscard]] inline constexpr bool snesSdd1StableRomAddress(u32 addr) {
		const u8 bank = static_cast<u8>((addr >> 16) & 0xFFu);
		return bank <= 0x1Fu || (bank >= 0x40u && bank <= 0x7Fu) || (bank >= 0x80u && bank <= 0x9Fu);
	}

	// Hardware-register bus (PPU/APU/CPU/DMA) hooked at $2000-$5FFF of the
	// system banks. Without an attached SnesIo the bus returns 0 and ignores
	// writes (useful for isolated CPU tests).
	class SnesIo {
	public:
		virtual ~SnesIo() = default;
		virtual u8 read(u32 addr) = 0;
		virtual void write(u32 addr, u8 value) = 0;
	};

	class SnesBus {
	public:
		friend class SnesMachine;
		void setIo(SnesIo* io) {
			io_ = io;
		}
		// Attach a Cx4 coprocessor for $6000-$7FFF in the system banks.
		// Without one this range keeps its normal SRAM/expansion behavior.
		void setCx4(SnesCx4* cx4) {
			cx4_ = cx4;
		}
		// DSP-1 cartridge I/O mapping (Super Mario Kart and other DSP-1 titles).
		void setDsp1(SnesDsp1* dsp1) {
			dsp1_ = dsp1;
		}
		// Super FX / Super FX 2 cartridge mapping and shared 128 KiB GSU RAM.
		void setSuperFx(bool enabled, bool gsu2 = false);
		bool superFxEnabled() const {
			return superFx_;
		}
		void clearGsuRam() {
			std::fill(gsuRam_.begin(), gsuRam_.end(), static_cast<u8>(0));
		}
		u8 gsuRamRead(u32 offset) const {
			return gsuRam_.empty() ? 0 : gsuRam_[offset & (kSnesGsuRamSize - 1)];
		}
		void gsuRamWrite(u32 offset, u8 value) {
			if (!gsuRam_.empty()) {
				gsuRam_[offset & (kSnesGsuRamSize - 1)] = value;
			}
		}
		// GSU-side 24-bit bus accesses (ROM or shared RAM banks $70-$73).
		u8 gsuRead(u32 addr) const;
		void gsuWrite(u32 addr, u8 value);
		// Maps the ROM image and allocates WRAM/SRAM. Returns false when the
		// image is empty or the map mode is not LoROM/HiROM/ExHiROM.
		bool load(const SnesRom &rom);
		// Same without a SnesRom container (tests and tools).
		bool loadRaw(std::vector<u8> romData, bool hiRom, u32 sramSize);

		u8 read(u32 addr) const;
		void write(u32 addr, u8 value);
		u16 read16(u32 addr) const {
			return static_cast<u16>(read(addr) | (read(addr + 1) << 8));
		}
		u32 read24(u32 addr) const {
			return read(addr) | (static_cast<u32>(read(addr + 1)) << 8) | (static_cast<u32>(read(addr + 2)) << 16);
		}
		void write16(u32 addr, u16 value) {
			write(addr, static_cast<u8>(value & 0xFF));
			write(addr + 1, static_cast<u8>(value >> 8));
		}
		void write24(u32 addr, u32 value) {
			write(addr, static_cast<u8>(value & 0xFF));
			write(addr + 1, static_cast<u8>((value >> 8) & 0xFF));
			write(addr + 2, static_cast<u8>((value >> 16) & 0xFF));
		}

		bool hiRom() const {
			return hiRom_;
		}
		bool fastRom() const {
			return fastRom_;
		}
		u32 romSize() const {
			return static_cast<u32>(rom_.size());
		}

		// True when `addr` maps to ROM and returns the (mirrored) linear file
		// offset. `addr` is a full 24-bit address (bank << 16 | offset).
		bool romOffset(u32 addr, u32 &offset) const;
		// Reads a byte through the ROM map; returns 0xFF outside ROM.
		u8 readRom(u32 addr) const;
		u16 readRom16(u32 addr) const {
			return static_cast<u16>(readRom(addr) | (readRom(addr + 1) << 8));
		}

		std::vector<u8> &wram() {
			return wram_;
		}
		const std::vector<u8> &wram() const {
			return wram_;
		}
		std::vector<u8> &sram() {
			return sram_;
		}
		const std::vector<u8> &sram() const {
			return sram_;
		}
		bool sramDirty() const {
			return sramDirty_;
		}
		void clearSramDirty() {
			sramDirty_ = false;
		}
		// Cartridge SRAM persistence (.srm): exact-size validation and atomic
		// temp+replace writes, matching the Mega Drive host convention.
		bool loadSramFile(const std::string &path);
		bool saveSramFile(const std::string &path);
		const std::vector<u8> &rom() const {
			return rom_;
		}
		SnesSdd1 &sdd1() {
			return sdd1_;
		}
		const SnesSdd1 &sdd1() const {
			return sdd1_;
		}
		bool sdd1Enabled() const {
			return sdd1Enabled_;
		}

		// Optional diagnostic hook for hardware-register accesses in the
		// system banks ($2000-$5FFF). Not used by the emulation path itself.
		std::function<void(u32 addr, u8 value, bool write)> ioObserver;

	private:
		bool sramOffset(u32 addr, u32 &offset) const;
		void resetStorage();

		std::vector<u8> rom_;
		std::vector<u8> wram_;
		std::vector<u8> sram_;
		std::vector<u8> gsuRam_;
		bool sramDirty_ = false;
		bool hiRom_ = false;
		bool exHiRom_ = false;
		bool fastRom_ = false;
		bool superFx_ = false;
		bool superFxGsu2_ = false;
		SnesIo* io_ = nullptr;
		SnesCx4* cx4_ = nullptr;
		SnesDsp1* dsp1_ = nullptr;
		bool dsp1Offset(u32 addr, u16 &offset) const;
		// S-DD1 decompression mutates state on ROM reads, so the mapper lives
		// behind a mutable member and SnesBus::read stays const.
		mutable SnesSdd1 sdd1_;
		bool sdd1Enabled_ = false;
	};

} // namespace RetroRecomp::snes
