#pragma once
// PlayStation GPU colour conversion helpers (15-bit BGR555).
#include "core/psx/psx_types.h"
#include <algorithm>

namespace RetroRecomp::psx::gpu {

	struct RGB32 {
		u8 r = 0, g = 0, b = 0, pad = 0;
		u32 word = 0;

		static RGB32 from_word(u32 value) {
			RGB32 out;
			out.word = value;
			out.r = static_cast<u8>(value & 0xFF);
			out.g = static_cast<u8>((value >> 8) & 0xFF);
			out.b = static_cast<u8>((value >> 16) & 0xFF);
			out.pad = static_cast<u8>((value >> 24) & 0xFF);
			return out;
		}
	};

	struct RGB16 {
		u16 r : 5;
		u16 g : 5;
		u16 b : 5;
		u16 mask : 1;
		u16 word = 0;

		static RGB16 from_word(u16 value) {
			RGB16 out;
			out.word = value;
			out.r = static_cast<u16>(value & 0x1F);
			out.g = static_cast<u16>((value >> 5) & 0x1F);
			out.b = static_cast<u16>((value >> 10) & 0x1F);
			out.mask = static_cast<u16>((value >> 15) & 1);
			return out;
		}

		static RGB16 from_RGB(u8 r8, u8 g8, u8 b8) {
			RGB16 out;
			out.r = static_cast<u16>((r8 * 31 + 127) / 255);
			out.g = static_cast<u16>((g8 * 31 + 127) / 255);
			out.b = static_cast<u16>((b8 * 31 + 127) / 255);
			out.mask = 0;
			out.word = static_cast<u16>(out.r | (out.g << 5) | (out.b << 10));
			return out;
		}

		void multiply(u8 r8, u8 g8, u8 b8) {
			r = static_cast<u16>(std::min<u32>(31, (r * r8) / 128));
			g = static_cast<u16>(std::min<u32>(31, (g * g8) / 128));
			b = static_cast<u16>(std::min<u32>(31, (b * b8) / 128));
			word = static_cast<u16>((word & 0x8000) | r | (g << 5) | (b << 10));
		}
	};

} // namespace RetroRecomp::psx::gpu
