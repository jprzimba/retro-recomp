#pragma once

#include "core/psx/hardware/addressable.h"
#include "core/psx/hardware/map.h"
#include "core/psx/psx_types.h"

#include <array>
#include <memory>

namespace RetroRecomp::psx::memory {

	class Expansion : public memory::Addressable<memory::EXPANSION_1_SIZE> {
	public:
		explicit Expansion(const fs::path &path);
	};

} // namespace memory
