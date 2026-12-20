#include "core/psx/hardware/io/cdrom_disk.h"

#include "core/psx/util/log.h"

#include <algorithm>
#include <array>

namespace RetroRecomp::psx::io {

void CdromDisk::init_from_bin(const std::string& bin_path) {
  filepath = bin_path;
  m_memory = nullptr;
  m_memorySize = 0;
  create_track_for_bin(bin_path);

  m_tracks[0].file.open(bin_path, std::ios::binary | std::ios::in);
}

void CdromDisk::init_from_memory(const u8* data, size_t size) {
  m_memory = data;
  m_memorySize = size;
  m_tracks.clear();
  if (!data || size < SECTOR_SIZE) {
    return;
  }
  CdromTrack bin_track{};
  bin_track.number = 1;
  bin_track.type = CdromTrack::DataType::Data;
  bin_track.frame_count = static_cast<u32>(size / SECTOR_SIZE);
  m_tracks.emplace_back(std::move(bin_track));
}

void CdromDisk::init_from_cue(const std::string& cue_path) {
  // Parse the first BINARY FILE entry; the PSX core uses single-track data
  // images. Audio tracks are outside the experimental baseline.
  std::ifstream cue(cue_path, std::ios::in);
  if (!cue) {
    return;
  }
  std::string line;
  std::string fileName;
  while (std::getline(cue, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    std::string upper = line;
    for (char& c : upper) {
      if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    if (upper.find("FILE") != std::string::npos && upper.find("BINARY") != std::string::npos) {
      const auto q1 = line.find('"');
      const auto q2 = (q1 == std::string::npos) ? std::string::npos : line.find('"', q1 + 1);
      if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
        fileName = line.substr(q1 + 1, q2 - q1 - 1);
      } else {
        const auto p = line.find("FILE");
        if (p != std::string::npos) {
          const auto b = upper.find("BINARY", p);
          if (b != std::string::npos) {
            fileName = line.substr(p + 4, b - (p + 4));
            while (!fileName.empty() && (fileName.front() == ' ' || fileName.front() == '\t')) fileName.erase(fileName.begin());
            while (!fileName.empty() && (fileName.back() == ' ' || fileName.back() == '\t')) fileName.pop_back();
          }
        }
      }
      break;
    }
  }
  if (fileName.empty()) {
    return;
  }
  std::filesystem::path full = std::filesystem::path(cue_path).parent_path() / std::filesystem::path(fileName);
  init_from_bin(full.string());
}

buffer CdromDisk::read(CdromPosition pos, CdromTrack::DataType& sector_type) {
  auto track = get_track_by_pos(pos);

  if (!track) {
    LOG_WARN_CDROM("Reading failed, no disk loaded");
    sector_type = CdromTrack::DataType::Invalid;
    return {};
  }

  buffer sector_buf(SECTOR_SIZE);

  // Convert physical position (as on real CDROMs) to logical (as on .BIN files)
  if (track->number == 1 && track->type == CdromTrack::DataType::Data)
    pos.physical_to_logical();

  LOG_INFO_CDROM("Reading {} track: {:02} pos: {}", track->type_to_str(), track->number, pos.to_str());

  const auto seek_pos = pos.to_lba() * SECTOR_SIZE;
  if (m_memory) {
    if (seek_pos + SECTOR_SIZE <= m_memorySize) {
      std::copy(m_memory + seek_pos, m_memory + seek_pos + SECTOR_SIZE, sector_buf.begin());
    } else {
      std::fill(sector_buf.begin(), sector_buf.end(), 0);
    }
  } else {
    track->file.seekg(seek_pos);
    track->file.read((char*)sector_buf.data(), SECTOR_SIZE);
  }

  sector_type = track->type;
  return sector_buf;
}

void CdromDisk::create_track_for_bin(const std::string& bin_path) {
  CdromTrack bin_track{};

  const auto filesize = fs::file_size(bin_path);
  if (filesize == 0)
    return;

  bin_track.filepath = bin_path;
  bin_track.number = 1;  // Track number 01
  bin_track.type = CdromTrack::DataType::Data;
  bin_track.frame_count = static_cast<u32>(filesize) / SECTOR_SIZE;
  // the rest of the fields are correct as default-initialized

  m_tracks.clear();
  m_tracks.emplace_back(std::move(bin_track));
}

}  // namespace io