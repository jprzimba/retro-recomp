#include "core/psx/hardware/expansion.h"


#include "core/psx/util/load_file.h"

#include <algorithm>
#include <array>
#include <memory>

namespace RetroRecomp::psx::memory {

Expansion::Expansion(fs::path const& bootstrap_path) {
  // Init Expansion memory with 0xFF
  m_data = std::make_unique<std::array<byte, memory::EXPANSION_1_SIZE>>();
  std::fill(m_data->begin(), m_data->end(), byte{0});

  // Load bootstrap
  if (!bootstrap_path.empty()) {
    auto buf = util::loadFile(bootstrap_path);
    Ensures(buf.size() <= memory::EXPANSION_1_SIZE);
    std::copy(buf.begin(), buf.end(), m_data->begin());
  }

  // Set cheat (Action Replay) switch to ON
  (*m_data.get())[0x20018] = 1;
}

}  // namespace memory
