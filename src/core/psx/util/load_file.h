#pragma once
// File loading helper for PSX core data files.
#include "core/psx/psx_types.h"
#include <fstream>

namespace RetroRecomp::psx::util {
	inline buffer loadFile(const fs::path &path) {
		std::ifstream f(path, std::ios::binary | std::ios::ate);
		if (!f) {
			return {};
		}
		const std::streamsize size = f.tellg();
		if (size <= 0) {
			return {};
		}
		f.seekg(0, std::ios::beg);
		buffer out(static_cast<size_t>(size));
		if (!f.read(reinterpret_cast<char *>(out.data()), size)) {
			return {};
		}
		return out;
	}
} // namespace RetroRecomp::psx::util
