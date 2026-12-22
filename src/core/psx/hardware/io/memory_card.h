#pragma once
// PlayStation memory card model (128 KiB raw image) for controller ports 1/2.
//
// The card implements the Sony serial protocol on the joypad/SIO port
// ($1F801040): address byte 81h followed by Read (52h), Write (57h) or Get ID
// (53h) commands, 128-byte sectors, MSB^LSB^data checksum and the Good/Bad
// memory-end byte. Card images are persisted as raw 128 KiB .mcd files and are
// also captured in PSX save states.
#include "core/psx/psx_types.h"

#include <array>
#include <string>
#include <vector>

namespace RetroRecomp::psx {
	struct PsxStateIo;
}

namespace RetroRecomp::psx::io {

	class MemoryCard {
	public:
		static constexpr u32 kSize = 128u * 1024u;
		static constexpr u32 kSectorSize = 128u;
		static constexpr u32 kSectorCount = kSize / kSectorSize;
		static constexpr const char* kCard1FileName = "memory_card_1.mcd";
		static constexpr const char* kCard2FileName = "memory_card_2.mcd";

		struct TransferResult {
			u8 data = 0xFF;
			bool ack = true;
			bool complete = false;
		};

		MemoryCard();

		// Restores a preformatted blank Sony memory card (MC header, free
		// directory entries, broken-sector table and write-test frame).
		void format();
		// Resets only the serial protocol state; card contents survive a soft
		// console reset or port deselection.
		void resetTransfer();

		// Exchanges one byte on the SIO bus. The address byte 81h is handled by
		// the joypad which selects this card and then calls transfer(0x81).
		TransferResult transfer(u8 value);

		bool loadImage(const u8* data, size_t size, std::string* error = nullptr);
		bool loadFile(const std::string &path, std::string &error);
		bool saveFile(const std::string &path, std::string &error) const;

		const u8* image() const {
			return image_.data();
		}
		u8* image() {
			return image_.data();
		}
		u32 imageSize() const {
			return static_cast<u32>(image_.size());
		}
		bool dirty() const {
			return dirty_;
		}
		void clearDirty() {
			dirty_ = false;
		}
		void markDirty() {
			dirty_ = true;
		}

	private:
		friend struct ::RetroRecomp::psx::PsxStateIo;

		enum class Command : u8 {
			None = 0,
			Read = 1,
			Write = 2,
			GetId = 3,
			Invalid = 4,
		};

		void resetTransaction();
		static u32 sectorOf(u8 msb, u8 lsb) {
			return (static_cast<u32>(msb) << 8) | static_cast<u32>(lsb);
		}
		u8 checksumFor(u32 sector, u8 msb, u8 lsb) const;
		static u8 checksumForData(u8 msb, u8 lsb, const u8* data, u32 size);

		std::vector<u8> image_ {};
		u8 flag_ = 0x08;
		bool dirty_ = false;

		// Serial protocol state.
		Command command_ = Command::None;
		u8 step_ = 0;
		u8 addrMsb_ = 0;
		u8 addrLsb_ = 0;
		u8 prevByte_ = 0;
		u8 checksum_ = 0;
		u8 receivedChecksum_ = 0;
		bool sectorValid_ = true;
		u8 dataIndex_ = 0;
		std::array<u8, kSectorSize> writeBuf_ {};
	};

} // namespace RetroRecomp::psx::io
