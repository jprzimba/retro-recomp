#pragma once
// PlayStation core shared scalar types and aliases.
#include "common/types.h"
#include <filesystem>
#include <functional>
#include <vector>
#include "core/psx/util/log.h"

namespace RetroRecomp::psx {
	using byte = u8;
	using address = u32;
	using buffer = std::vector<u8>;
	namespace fs = std::filesystem;
	// Progress callback for long disc operations (bytes done / total bytes).
	using PsxProgressCallback = std::function<void(u64 done, u64 total)>;
}
