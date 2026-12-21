#include "core/psx/hardware/io/cdrom_disk.h"

#include "core/psx/util/log.h"
#include "core/psx/disc.h"

#include <algorithm>
#include <array>

namespace RetroRecomp::psx::io {

	void CdromDisk::init_from_bin(const std::string &bin_path) {
		filepath = bin_path;
		m_memory = nullptr;
		m_memorySize = 0;
		create_track_for_bin(bin_path);

		if (!m_tracks.empty()) {
			m_tracks[0].file.open(bin_path, std::ios::binary | std::ios::in);
		}
	}

	void CdromDisk::init_from_memory(const u8* data, size_t size) {
		m_memory = data;
		m_memorySize = size;
		m_tracks.clear();
		if (!data || size < SECTOR_SIZE) {
			return;
		}
		CdromTrack bin_track {};
		bin_track.number = 1;
		bin_track.type = CdromTrack::DataType::Data;
		bin_track.start = CdromPosition::from_lba(PREGAP_FRAME_COUNT);
		bin_track.frame_count = static_cast<u32>(size / SECTOR_SIZE);
		bin_track.data_size_bytes = size;
		m_tracks.emplace_back(std::move(bin_track));
	}

	void CdromDisk::init_from_memory_tracks(const u8* data, size_t size, const std::vector<CdromMemoryTrack> &tracks) {
		m_memory = data;
		m_memorySize = size;
		m_tracks.clear();
		if (!data || size < SECTOR_SIZE || tracks.empty()) {
			return;
		}
		const bool firstData = tracks.front().type == CdromTrack::DataType::Data;
		u32 cursor = firstData ? PREGAP_FRAME_COUNT : 0;
		for (const auto &src : tracks) {
			CdromTrack track {};
			track.number = src.number;
			track.type = src.type;
			track.start = CdromPosition::from_lba(cursor + src.pregap_frames);
			track.pregap = CdromPosition::from_lba(src.pregap_frames);
			track.offset = src.index01_frames;
			track.frame_count = src.frame_count;
			track.memory_offset_bytes = src.data_offset;
			track.data_size_bytes = src.data_size;
			cursor = track.start.to_lba() + track.frame_count;
			m_tracks.emplace_back(std::move(track));
		}
	}

	void CdromDisk::init_from_cue(const std::string &cue_path) {
		filepath = cue_path;
		m_memory = nullptr;
		m_memorySize = 0;
		m_tracks.clear();

		std::vector<PsxCueTrack> cueTracks;
		if (!parsePsxCue(cue_path, cueTracks)) {
			return;
		}
		for (const auto &src : cueTracks) {
			CdromTrack track {};
			track.number = src.number;
			track.type = src.audio ? CdromTrack::DataType::Audio : CdromTrack::DataType::Data;
			track.filepath = src.filePath;
			track.start = CdromPosition::from_lba(src.startLba);
			track.pregap = CdromPosition::from_lba(src.pregapFrames);
			track.offset = src.index01Frames;
			track.frame_count = src.frameCount;
			track.data_size_bytes = src.fileSizeBytes;
			track.file.open(src.filePath, std::ios::binary | std::ios::in);
			if (!track.file) {
				m_tracks.clear();
				return;
			}
			m_tracks.emplace_back(std::move(track));
		}
	}

	buffer CdromDisk::read(CdromPosition pos, CdromTrack::DataType &sector_type) {
		auto track = get_track_by_pos(pos);

		if (!track) {
			LOG_WARN_CDROM("Reading failed, no disk loaded");
			sector_type = CdromTrack::DataType::Invalid;
			return {};
		}

		buffer sector_buf(SECTOR_SIZE);
		const u32 pos_lba = pos.to_lba();
		const u32 start_lba = track->start.to_lba();
		const u64 relative = (pos_lba >= start_lba) ? static_cast<u64>(pos_lba - start_lba) : 0u;
		const u64 seek_pos = (relative + static_cast<u64>(track->offset)) * SECTOR_SIZE;

		LOG_INFO_CDROM("Reading {} track: {:02} pos: {}", track->type_to_str(), track->number, pos.to_str());

		if (m_memory) {
			const u64 absolute = track->memory_offset_bytes + seek_pos;
			if (seek_pos + SECTOR_SIZE <= track->data_size_bytes && absolute + SECTOR_SIZE <= m_memorySize) {
				std::copy(m_memory + absolute, m_memory + absolute + SECTOR_SIZE, sector_buf.begin());
			} else {
				std::fill(sector_buf.begin(), sector_buf.end(), 0);
			}
		} else {
			track->file.clear();
			track->file.seekg(static_cast<std::streamoff>(seek_pos));
			track->file.read(reinterpret_cast<char*>(sector_buf.data()), SECTOR_SIZE);
			if (static_cast<u32>(track->file.gcount()) != SECTOR_SIZE) {
				std::fill(sector_buf.begin(), sector_buf.end(), 0);
			}
		}

		sector_type = track->type;
		return sector_buf;
	}

	void CdromDisk::create_track_for_bin(const std::string &bin_path) {
		CdromTrack bin_track {};

		const auto filesize = fs::file_size(bin_path);
		if (filesize == 0) {
			m_tracks.clear();
			return;
		}

		bin_track.filepath = bin_path;
		bin_track.number = 1; // Track number 01
		bin_track.type = CdromTrack::DataType::Data;
		bin_track.start = CdromPosition::from_lba(PREGAP_FRAME_COUNT);
		bin_track.frame_count = static_cast<u32>(filesize) / SECTOR_SIZE;
		bin_track.data_size_bytes = filesize;
		// the rest of the fields are correct as default-initialized

		m_tracks.clear();
		m_tracks.emplace_back(std::move(bin_track));
	}

} // namespace io
