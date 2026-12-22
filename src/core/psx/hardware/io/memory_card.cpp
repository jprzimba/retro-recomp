#include "core/psx/hardware/io/memory_card.h"

#include "common/paths.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <windows.h>

namespace RetroRecomp::psx::io {
	namespace {
		constexpr u8 kFlagDirectoryUnread = 0x08;
		constexpr u8 kFlagWriteError = 0x04;

		std::string parentDirectory(const std::string &path) {
			const auto parent = std::filesystem::path(toWide(path)).parent_path();
			return toUtf8(parent.wstring());
		}
	}

	MemoryCard::MemoryCard() :
		image_(kSize, 0) {
		format();
	}

	void MemoryCard::resetTransaction() {
		command_ = Command::None;
		step_ = 0;
		addrMsb_ = 0;
		addrLsb_ = 0;
		prevByte_ = 0;
		checksum_ = 0;
		receivedChecksum_ = 0;
		sectorValid_ = true;
		dataIndex_ = 0;
		writeBuf_.fill(0);
	}

	void MemoryCard::resetTransfer() {
		resetTransaction();
	}

	void MemoryCard::format() {
		image_.assign(kSize, 0);
		// Header frame (block 0, frame 0): "MC" + XOR checksum 0Eh.
		image_[0] = 'M';
		image_[1] = 'C';
		image_[0x7F] = 0x0E;
		// Directory frames 1..15: allocation state 000000A0h (free, freshly
		// formatted), little-endian bytes A0 00 00 00, checksum = XOR = A0h.
		for (u32 frame = 1; frame <= 15; ++frame) {
			const size_t off = static_cast<size_t>(frame) * kSectorSize;
			image_[off + 0] = 0xA0;
			image_[off + 0x7F] = 0xA0;
		}
		// Broken sector list (frames 16..35): FFFFFFFFh = none, checksum 0.
		for (u32 frame = 16; frame <= 35; ++frame) {
			const size_t off = static_cast<size_t>(frame) * kSectorSize;
			image_[off + 0] = 0xFF;
			image_[off + 1] = 0xFF;
			image_[off + 2] = 0xFF;
			image_[off + 3] = 0xFF;
			image_[off + 0x7F] = 0x00;
		}
		// Broken sector replacement data (36..55) and unused frames (56..62)
		// are typically FFh-filled.
		for (u32 frame = 36; frame <= 62; ++frame) {
			const size_t off = static_cast<size_t>(frame) * kSectorSize;
			std::fill(image_.begin() + static_cast<std::ptrdiff_t>(off),
				image_.begin() + static_cast<std::ptrdiff_t>(off + kSectorSize),
				static_cast<u8>(0xFF));
		}
		// Write test frame (block 0, frame 63) mirrors the header frame.
		const size_t testOff = static_cast<size_t>(63) * kSectorSize;
		image_[testOff + 0] = 'M';
		image_[testOff + 1] = 'C';
		image_[testOff + 0x7F] = 0x0E;

		flag_ = kFlagDirectoryUnread;
		dirty_ = false;
		resetTransaction();
	}

	u8 MemoryCard::checksumFor(u32 sector, u8 msb, u8 lsb) const {
		u8 sum = static_cast<u8>(msb ^ lsb);
		const size_t base = static_cast<size_t>(sector) * kSectorSize;
		if (base + kSectorSize <= image_.size()) {
			for (u32 i = 0; i < kSectorSize; ++i) {
				sum = static_cast<u8>(sum ^ image_[base + i]);
			}
		}
		return sum;
	}

	u8 MemoryCard::checksumForData(u8 msb, u8 lsb, const u8* data, u32 size) {
		u8 sum = static_cast<u8>(msb ^ lsb);
		for (u32 i = 0; i < size; ++i) {
			sum = static_cast<u8>(sum ^ data[i]);
		}
		return sum;
	}

	MemoryCard::TransferResult MemoryCard::transfer(u8 value) {
		TransferResult result;
		result.data = 0xFF;

		if (command_ == Command::None) {
			// Address byte: 81h selects memory card access. The card does not
			// drive data on the address byte (high-Z reads as FFh).
			if (step_ == 0) {
				if (value == 0x81) {
					step_ = 1;
					result.data = 0xFF;
					result.ack = true;
					result.complete = false;
				} else {
					result.data = 0xFF;
					result.ack = false;
					result.complete = true;
					resetTransaction();
				}
				return result;
			}
			// Command byte.
			switch (value) {
				case 0x52: // 'R' Read
					command_ = Command::Read;
					break;
				case 0x57: // 'W' Write
					command_ = Command::Write;
					break;
				case 0x53: // 'S' Get ID
					command_ = Command::GetId;
					break;
				default:
					// Invalid command: return FLAG, then abort. The joypad
					// deselects the card after this byte.
					result.data = flag_;
					result.ack = false;
					result.complete = true;
					resetTransaction();
					return result;
			}
			step_ = 0;
			result.data = flag_;
			result.ack = true;
			result.complete = false;
			return result;
		}

		if (command_ == Command::Read) {
			const u32 sector = sectorOf(addrMsb_, addrLsb_);
			if (step_ == 0) {
				++step_;
				result.data = 0x5A;
			} else if (step_ == 1) {
				++step_;
				result.data = 0x5D;
			} else if (step_ == 2) {
				addrMsb_ = value;
				++step_;
				result.data = 0x00;
			} else if (step_ == 3) {
				addrLsb_ = value;
				const u32 requested = sectorOf(addrMsb_, addrLsb_);
				sectorValid_ = requested < kSectorCount;
				checksum_ = sectorValid_ ? checksumFor(requested, addrMsb_, addrLsb_) : 0;
				++step_;
				// The response to the LSB is the previously sent MSB.
				result.data = addrMsb_;
			} else if (step_ == 4) {
				++step_;
				result.data = 0x5C;
			} else if (step_ == 5) {
				++step_;
				result.data = 0x5D;
			} else if (step_ == 6) {
				++step_;
				result.data = sectorValid_ ? static_cast<u8>((sector >> 8) & 0xFFu) : 0xFF;
			} else if (step_ == 7) {
				if (!sectorValid_) {
					result.data = 0xFF;
					result.ack = false;
					result.complete = true;
					resetTransaction();
					return result;
				}
				++step_;
				dataIndex_ = 0;
				result.data = static_cast<u8>(sector & 0xFFu);
			} else if (step_ < 8 + kSectorSize) {
				const u32 index = static_cast<u32>(step_ - 8);
				result.data = image_[static_cast<size_t>(sector) * kSectorSize + index];
				++step_;
			} else if (step_ == 8 + kSectorSize) {
				++step_;
				result.data = checksum_;
			} else {
				result.data = 0x47; // 'G' Good
				result.ack = false;
				result.complete = true;
				resetTransaction();
				return result;
			}
			result.ack = true;
			result.complete = false;
			return result;
		}

		if (command_ == Command::Write) {
			if (step_ == 0) {
				++step_;
				result.data = 0x5A;
			} else if (step_ == 1) {
				++step_;
				result.data = 0x5D;
			} else if (step_ == 2) {
				addrMsb_ = value;
				prevByte_ = value;
				++step_;
				result.data = 0x00;
			} else if (step_ == 3) {
				addrLsb_ = value;
				sectorValid_ = sectorOf(addrMsb_, addrLsb_) < kSectorCount;
				const u8 echo = prevByte_;
				prevByte_ = value;
				++step_;
				result.data = echo;
			} else if (step_ < 4 + kSectorSize) {
				const u32 index = static_cast<u32>(step_ - 4);
				writeBuf_[index] = value;
				const u8 echo = prevByte_;
				prevByte_ = value;
				++step_;
				result.data = echo;
			} else if (step_ == 4 + kSectorSize) {
				receivedChecksum_ = value;
				const u8 echo = prevByte_;
				prevByte_ = value;
				++step_;
				result.data = echo;
			} else if (step_ == 5 + kSectorSize) {
				++step_;
				result.data = 0x5C;
			} else if (step_ == 6 + kSectorSize) {
				++step_;
				result.data = 0x5D;
			} else {
				const u32 sector = sectorOf(addrMsb_, addrLsb_);
				const u8 expected = checksumForData(addrMsb_, addrLsb_, writeBuf_.data(), kSectorSize);
				u8 endByte = 0xFF;
				if (!sectorValid_) {
					endByte = 0xFF;
					flag_ = static_cast<u8>(flag_ | kFlagWriteError);
				} else if (expected != receivedChecksum_) {
					endByte = 0x4E; // 'N' Bad checksum
					flag_ = static_cast<u8>(flag_ | kFlagWriteError);
				} else {
					const size_t base = static_cast<size_t>(sector) * kSectorSize;
					std::memcpy(image_.data() + base, writeBuf_.data(), kSectorSize);
					// The directory-read flag is cleared when a write succeeds
					// (games usually write dummy sector 3Fh after reading the
					// directory).
					flag_ = static_cast<u8>(flag_ & ~kFlagDirectoryUnread);
					dirty_ = true;
					endByte = 0x47; // 'G' Good
				}
				result.data = endByte;
				result.ack = false;
				result.complete = true;
				resetTransaction();
				return result;
			}
			result.ack = true;
			result.complete = false;
			return result;
		}

		if (command_ == Command::GetId) {
			static constexpr std::array<u8, 8> kResponses = { 0x5A, 0x5D, 0x5C, 0x5D, 0x04, 0x00, 0x00, 0x80 };
			if (step_ < kResponses.size()) {
				result.data = kResponses[step_];
				++step_;
				if (step_ == kResponses.size()) {
					result.ack = false;
					result.complete = true;
					resetTransaction();
					return result;
				}
				result.ack = true;
				result.complete = false;
				return result;
			}
		}

		result.data = 0xFF;
		result.ack = false;
		result.complete = true;
		resetTransaction();
		return result;
	}

	bool MemoryCard::loadImage(const u8* data, size_t size, std::string* error) {
		if (!data || size != kSize) {
			if (error) {
				*error = "memory card image must be exactly 128 KiB";
			}
			return false;
		}
		std::vector<u8> next(data, data + size);
		image_ = std::move(next);
		flag_ = kFlagDirectoryUnread;
		dirty_ = false;
		resetTransaction();
		if (error) {
			error->clear();
		}
		return true;
	}

	bool MemoryCard::loadFile(const std::string &path, std::string &error) {
		std::ifstream in(toWide(path), std::ios::binary | std::ios::ate);
		if (!in) {
			error = "cannot open memory card: " + path;
			return false;
		}
		const auto fileSize = in.tellg();
		if (fileSize != static_cast<std::streamoff>(kSize)) {
			error = "memory card image is not 128 KiB: " + path;
			return false;
		}
		std::vector<u8> bytes(kSize);
		in.seekg(0);
		in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (!in) {
			error = "failed to read memory card: " + path;
			return false;
		}
		std::string ignore;
		return loadImage(bytes.data(), bytes.size(), &ignore);
	}

	bool MemoryCard::saveFile(const std::string &path, std::string &error) const {
		const std::string parent = parentDirectory(path);
		if (!parent.empty()) {
			std::error_code ec;
			std::filesystem::create_directories(toWide(parent), ec);
		}
		const std::string temp = path + ".tmp";
		std::ofstream out(toWide(temp), std::ios::binary | std::ios::trunc);
		if (!out) {
			error = "cannot create memory card: " + path;
			return false;
		}
		out.write(reinterpret_cast<const char*>(image_.data()), static_cast<std::streamsize>(image_.size()));
		out.flush();
		const bool ok = static_cast<bool>(out);
		out.close();
		if (!ok) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "failed to write memory card: " + path;
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "cannot replace memory card: " + path;
			return false;
		}
		error.clear();
		return true;
	}

} // namespace RetroRecomp::psx::io
