#pragma once
#include "common/types.h"

namespace RetroRecomp {
	// CRC-32 (IEEE 802.3), used for generated-code integrity checks.
	u32 crc32(const void* data, size_t size, u32 seed = 0);
} // namespace RetroRecomp
