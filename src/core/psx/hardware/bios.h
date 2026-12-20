#pragma once
// PlayStation BIOS ROM container (512 KiB image mapped at $1FC00000).
#include "core/psx/hardware/addressable.h"
#include "core/psx/hardware/map.h"

namespace RetroRecomp::psx::bios {

	class Bios : public memory::Addressable<memory::BIOS_SIZE> {
	public:
		Bios() = default;
		explicit Bios(const fs::path &path);
		bool load(const fs::path &path);
		bool loaded() const {
			return loaded_;
		}

	private:
		bool loaded_ = false;
	};

} // namespace RetroRecomp::psx::bios
