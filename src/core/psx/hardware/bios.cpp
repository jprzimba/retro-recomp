#include "core/psx/hardware/bios.h"
#include "core/psx/hardware/map.h"
#include "core/psx/util/load_file.h"
#include <algorithm>

namespace RetroRecomp::psx::bios {

	Bios::Bios(const fs::path &path) {
		load(path);
	}

	bool Bios::load(const fs::path &path) {
		const auto buf = util::loadFile(path);
		if (buf.size() != memory::BIOS_SIZE) {
			return false;
		}
		std::copy(buf.begin(), buf.end(), m_data->begin());
		loaded_ = true;
		return true;
	}

} // namespace RetroRecomp::psx::bios
