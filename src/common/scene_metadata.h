#pragma once
// Platform-neutral per-pixel scene reconstruction metadata exported alongside
// the classic 2D framebuffer. Future Enhanced / RTX Remastered renderers use
// these layer, depth, transparency and motion-vector hints for 2.5D D3D12/DXR
// effects and DLSS temporal upscaling; Classic presentation ignores them.
#include "common/types.h"
#include <algorithm>
#include <vector>

namespace RetroRecomp {

	// Layer identifiers shared by the Mega Drive VDP (Plane A/B/Window) and the
	// SNES PPU (BG1-4). Bits in ScenePixel::layers use 1 << layerId.
	enum class SceneLayer : u8 {
		Layer0 = 0,
		Layer1 = 1,
		Layer2 = 2,
		Layer3 = 3,
		Object = 4,
		Backdrop = 5,
		Count = 6
	};

	inline constexpr u8 sceneLayerBit(SceneLayer layer) {
		return static_cast<u8>(1u << static_cast<u8>(layer));
	}

	namespace SceneFlags {
		inline constexpr u8 Opaque = 1u << 0;
		inline constexpr u8 ColorMath = 1u << 1;
		inline constexpr u8 Half = 1u << 2;
		inline constexpr u8 Shadow = 1u << 3;
		inline constexpr u8 Highlight = 1u << 4;
		inline constexpr u8 Window = 1u << 5;
	}

	struct ScenePixel {
		u8 layer = static_cast<u8>(SceneLayer::Backdrop);
		u8 depth = 255; // 0 = nearest, 255 = backdrop
		u8 layers = static_cast<u8>(1u << static_cast<u8>(SceneLayer::Backdrop));
		u8 flags = 0;
		s16 motionX = 0; // screen-space motion in source pixels since last frame
		s16 motionY = 0;
	};

	struct SceneMetadata {
		int width = 0;
		int height = 0;
		std::vector<ScenePixel> pixels;

		void reset(int newWidth, int newHeight) {
			width = newWidth;
			height = newHeight;
			const size_t count = static_cast<size_t>(std::max(0, width)) * static_cast<size_t>(std::max(0, height));
			if (pixels.size() != count) {
				pixels.resize(count);
			}
			clear();
		}
		void clear() {
			std::fill(pixels.begin(), pixels.end(), ScenePixel {});
		}
		ScenePixel &at(int x, int y) {
			return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
		}
		const ScenePixel &at(int x, int y) const {
			return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
		}
		ScenePixel* row(int y) {
			return pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
		}
		const ScenePixel* row(int y) const {
			return pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
		}
	};

	// Signed wrap-around difference for 10-bit PPU/VDP scroll values.
	inline s16 sceneScrollDelta(u16 current, u16 previous) {
		const int diff = (static_cast<int>(current) - static_cast<int>(previous)) & 0x3FF;
		return static_cast<s16>((diff >= 512 ? diff - 1024 : diff));
	}

} // namespace RetroRecomp
