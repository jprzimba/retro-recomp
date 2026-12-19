#pragma once
#include "common/types.h"

namespace RetroRecomp {
	// Returns lowercase hexadecimal SHA-256 digest.
	std::string sha256Hex(const void* data, size_t size);
} // namespace RetroRecomp
