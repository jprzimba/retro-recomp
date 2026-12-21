#pragma once

#include "core/psx/psx_types.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace RetroRecomp::psx::io {

	constexpr u32 SECTORS_PER_SECOND = 75;
	constexpr u32 SECTOR_SIZE = 2352;

	// Represents a position in mm:ss:ff (minute-second-frame) format
	struct CdromPosition {
		// track ('TT') is always 01
		u8 minutes {}; // 'MM'
		u8 seconds {}; // 'SS'
		u8 frames {}; // 'FF'

		CdromPosition() = default;
		constexpr CdromPosition(u8 minutes, u8 seconds, u8 frames) :
			minutes(minutes),
			seconds(seconds),
			frames(frames) { }

		static CdromPosition from_lba(u32 lba) {
			u8 minutes = (u8)((u32)lba / 60 / SECTORS_PER_SECOND);
			u8 seconds = (u8)((u32)lba % (60 * SECTORS_PER_SECOND) / SECTORS_PER_SECOND);
			u8 frames = (u8)((u32)lba % SECTORS_PER_SECOND);
			return CdromPosition(minutes, seconds, frames);
		}
		u32 to_lba() const {
			return (minutes * 60 * SECTORS_PER_SECOND) + (seconds * SECTORS_PER_SECOND) + frames;
		}
		std::string to_str() const {
			char buf[16];
			std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u", minutes, seconds, frames);
			return std::string(buf);
		}

		CdromPosition operator+(const CdromPosition &lhs) const {
			return from_lba(to_lba() + lhs.to_lba());
		}
		CdromPosition operator-(const CdromPosition &lhs) const {
			return from_lba(to_lba() - lhs.to_lba());
		}
		void physical_to_logical() {
			*this = *this - CdromPosition(0, 2, 0);
		}
		void logical_to_physical() {
			*this = *this + CdromPosition(0, 2, 0);
		}
	};

	using CdromSize = CdromPosition;

	static constexpr auto CDROM_INDEX_1_POS = CdromPosition(0, 2, 0);
	static constexpr auto PREGAP_FRAME_COUNT = SECTORS_PER_SECOND * 2;

	struct CdromTrack {
		enum class DataType {
			Invalid,
			Audio,
			Data,
		};

		DataType type { DataType::Invalid };
		std::string filepath;
		u32 number {};

		CdromSize pregap {};
		CdromPosition start {};

		u32 offset {}; // INDEX 01 frame offset inside the track file
		u32 frame_count {};
		u64 memory_offset_bytes {}; // byte offset inside an embedded memory image
		u64 data_size_bytes {}; // bytes available in this track's file/blob

		std::ifstream file;

		const char* type_to_str() const {
			switch (type) {
				case DataType::Invalid:
					return "Invalid";
				case DataType::Audio:
					return "Audio";
				case DataType::Data:
					return "Data";
				default:
					return "<unknown>";
			}
		}
	};

	struct CdromMemoryTrack {
		CdromTrack::DataType type = CdromTrack::DataType::Data;
		u32 number = 1;
		u32 pregap_frames = 0;
		u32 index01_frames = 0;
		u32 frame_count = 0;
		u64 data_offset = 0;
		u64 data_size = 0;
	};

	class CdromDisk {
	public:
		buffer read(CdromPosition pos, CdromTrack::DataType &sector_type);

		void init_from_bin(const std::string &bin_path);
		void init_from_cue(const std::string &cue_path);
		// Uses an in-memory raw MODE2/2352 disc image (embedded PSXCD100 disc).
		// The bytes must stay alive for as long as the disk is read.
		void init_from_memory(const u8* data, size_t size);
		// Uses an in-memory multi-track archive (embedded PSXCD200 disc).
		void init_from_memory_tracks(const u8* data, size_t size, const std::vector<CdromMemoryTrack> &tracks);

		const CdromTrack &track(u32 track_number) const {
			return m_tracks[track_number];
		}
		u8 get_track_count() const {
			const auto track_count = m_tracks.size();
			Ensures(track_count <= 99); // There can't be more than 99 tracks
			return static_cast<u8>(track_count);
		}

		CdromSize size() const {
			if (m_tracks.empty()) {
				return CdromPosition::from_lba(0);
			}
			const auto &last = m_tracks.back();
			const u32 end = last.start.to_lba() + last.frame_count;
			return CdromPosition::from_lba(end);
		}

		CdromPosition get_track_start(u32 track_number) const {
			if (track_number >= 1 && track_number <= m_tracks.size()) {
				return m_tracks[track_number - 1].start;
			}
			return CdromPosition::from_lba(0);
		}

		// Returns nullptr if the position is out of bounds of loaded tracks.
		CdromTrack* get_track_by_pos(CdromPosition pos) {
			const auto pos_lba = pos.to_lba();
			for (auto &track : m_tracks) {
				const auto start = track.start.to_lba();
				if (pos_lba >= start && pos_lba < start + track.frame_count) {
					return &track;
				}
			}
			return nullptr;
		}

		bool is_empty() const {
			return m_tracks.empty();
		}

	private:
		void create_track_for_bin(const std::string &bin_path);

		std::string filepath;
		std::vector<CdromTrack> m_tracks;
		const u8* m_memory = nullptr;
		size_t m_memorySize = 0;
	};

} // namespace io

namespace RetroRecomp::psx::util {

	inline u8 bcd_to_dec(u8 val) {
		return ((val / 16 * 10) + (val % 16));
	}

	inline u8 dec_to_bcd(u8 val) {
		return ((val / 10 * 16) + (val % 10));
	}

} // namespace util
