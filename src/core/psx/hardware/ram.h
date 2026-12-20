#pragma once

#include "core/psx/hardware/addressable.h"
#include "core/psx/hardware/map.h"
#include "core/psx/psx_types.h"

#include <array>
#include <memory>

namespace RetroRecomp::psx::memory {

	struct PSEXELoadInfo {
		u32 pc;
		u32 r28;
		u32 r29_r30;
	};

	class Ram : public Addressable<memory::RAM_SIZE> {
	public:
		explicit Ram(fs::path psxexe_path);
		bool load_executable(PSEXELoadInfo &out_psx_load_info) const; // Returns true on successful load
		const std::array<byte, RAM_SIZE> &data() const {
			return *m_data;
		}

	private:
		fs::path m_psxexe_path;
	};

	class Scratchpad : public Addressable<memory::SCRATCHPAD_SIZE> {
	public:
		explicit Scratchpad();
	};

} // namespace memory
