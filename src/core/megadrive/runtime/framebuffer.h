#pragma once
#include "common/scene_metadata.h"
#include "common/types.h"
#include <vector>

namespace RetroRecomp {

	struct FrameBuffer {
		static constexpr int Width = 320;
		static constexpr int Height = 224;
		std::vector<u32> pixels;
		// Per-pixel scene reconstruction hints exported alongside the classic
		// frame (layer, priority depth, layer masks, shadow/highlight motion).
		SceneMetadata scene;

		FrameBuffer() :
			pixels(Width * Height, 0xFF000000u) {
			scene.reset(Width, Height);
		}
		void clear(u32 color = 0xFF000000u) {
			std::fill(pixels.begin(), pixels.end(), color);
		}
		u32* row(int y) {
			return pixels.data() + static_cast<size_t>(y) * Width;
		}
		const u32* row(int y) const {
			return pixels.data() + static_cast<size_t>(y) * Width;
		}
		bool savePpm(const std::string &path) const;
		bool saveBmp(const std::string &path) const;
		bool savePng(const std::string &path) const;
	};

} // namespace RetroRecomp
