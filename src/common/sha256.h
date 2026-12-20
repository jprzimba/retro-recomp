#pragma once
#include "common/types.h"
#include <array>
#include <string>

namespace RetroRecomp {
	// Incremental SHA-256 so large CD images can be hashed without loading the
	// entire file into memory.
	class Sha256 {
	public:
		void update(const void* data, size_t size);
		// Finalizes the digest; the object must not be updated afterwards.
		std::string hexDigest();

	private:
		std::array<u32, 8> h_ = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
		u8 buf_[64] {};
		u64 total_ = 0;
		size_t used_ = 0;
		void block(const u8* p);
	};

	// Returns lowercase hexadecimal SHA-256 digest.
	std::string sha256Hex(const void* data, size_t size);
} // namespace RetroRecomp
