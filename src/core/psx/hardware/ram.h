#pragma once

#include "core/psx/hardware/addressable.h"
#include "core/psx/hardware/map.h"
#include "core/psx/psx_types.h"

#include <array>
#include <memory>

namespace RetroRecomp::psx {
	struct PsxStateIo;
}

namespace RetroRecomp::psx::memory {

	struct PSEXELoadInfo {
		u32 pc;
		u32 r28;
		u32 r29_r30;
	};

	class Ram : public Addressable<memory::RAM_SIZE> {
		friend struct ::RetroRecomp::psx::PsxStateIo;

	public:
		explicit Ram(fs::path psxexe_path);
		bool load_executable(PSEXELoadInfo &out_psx_load_info) const; // Returns true on successful load
		const std::array<byte, RAM_SIZE> &data() const {
			return *m_data;
		}

		// Page write epochs let the JIT detect self-modifying RAM without
		// re-reading every source instruction on every block entry.
		static constexpr u32 kPageShift = 6;
		static constexpr u32 kPageSize = 1u << kPageShift;
		void noteWrite(u32 offset) {
			++writeEpochs_[(offset & (RAM_SIZE - 1)) >> kPageShift];
		}
		u32 writeEpoch(u32 offset) const {
			return writeEpochs_[(offset & (RAM_SIZE - 1)) >> kPageShift];
		}

	private:
		fs::path m_psxexe_path;
		std::array<u32, RAM_SIZE / kPageSize> writeEpochs_ {};
	};

	class Scratchpad : public Addressable<memory::SCRATCHPAD_SIZE> {
	public:
		explicit Scratchpad();
	};

} // namespace memory
