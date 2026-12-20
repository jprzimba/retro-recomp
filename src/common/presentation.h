#pragma once
// Presentation geometry shared by the Mega Drive and SNES hosts.
//
// Both platforms upload a 320x224 presentation texture to the D3D11 renderer.
// The actual game picture may occupy a sub-rectangle of that texture: H32
// sources are 256 pixels wide and centred with 32-pixel side borders, and SNES
// scanline rendering can leave forced-blank overscan rows above and below the
// active display band (Street Fighter II/Alpha use INIDISP forced blank for
// top/bottom letterbox bars). The renderer maps that source rectangle onto the
// window; expanding the pass-1 viewport around the active rectangle lets the
// rasteriser crop the unused texture borders without a shader change.
#include <algorithm>

namespace RetroRecomp {

	inline constexpr int kPresentTextureWidth = 320;
	inline constexpr int kPresentTextureHeight = 224;

	// Source rectangle inside the 320x224 presentation texture, in texture
	// pixels. The default is the complete texture (Mega Drive H40 and SNES
	// pictures that use all 224 rows).
	struct PresentSourceRect {
		int x = 0;
		int y = 0;
		int width = kPresentTextureWidth;
		int height = kPresentTextureHeight;
	};

	// Pass-1 viewport in window pixels. It is the full-texture draw rectangle:
	// its edges can extend outside the render target when the source rectangle
	// is smaller than 320x224, and the rasteriser clips the unused borders.
	struct PresentViewport {
		float x = 0.0f;
		float y = 0.0f;
		float width = 0.0f;
		float height = 0.0f;
	};

	// Computes where the 320x224 texture must be drawn so that `source` maps
	// onto the presentation rectangle selected by the scaling options:
	//
	// - fillWindow stretches the active picture to the whole window (ignoring
	//   aspect ratio). Any source borders are cropped out rather than stretched
	//   into visible bars.
	// - wideScreen fills a 16:9-or-wider window completely; on narrower windows
	//   it fits the picture into a 16:9 box.
	// - otherwise the active picture keeps its native pixel-grid aspect
	//   (source.width / source.height), with integer scaling or fit-to-window.
	//   Deriving the aspect from the active rectangle keeps square pixels when
	//   forced-blank overscan bars are cropped: a 256x192 active SF2 band is
	//   presented at 4:3 instead of being stretched into the old 256x224 grid.
		[[nodiscard]] inline PresentViewport computePresentViewport(
			int windowWidth,
			int windowHeight,
			const PresentSourceRect &source,
			bool integerScale,
			bool wideScreen,
			bool fillWindow,
			int textureWidth = kPresentTextureWidth,
			int textureHeight = kPresentTextureHeight
		) {
			if (windowWidth <= 0 || windowHeight <= 0) {
				return {};
			}
			const int texW = std::max(1, textureWidth);
			const int texH = std::max(1, textureHeight);
			const int srcW = std::clamp(source.width, 1, texW);
			const int srcH = std::clamp(source.height, 1, texH);
			const int srcX = std::clamp(source.x, 0, texW - srcW);
			const int srcY = std::clamp(source.y, 0, texH - srcH);
		const float w = static_cast<float>(windowWidth);
		const float h = static_cast<float>(windowHeight);

		float vpWidth = 0.0f, vpHeight = 0.0f;
		const bool wideFill = wideScreen && (w / h >= (16.0f / 9.0f) - 0.001f);
		if (fillWindow || wideFill) {
			vpWidth = w;
			vpHeight = h;
		} else {
			const float nativeAspect = static_cast<float>(srcW) / static_cast<float>(srcH);
			const float targetAspect = wideScreen ? (16.0f / 9.0f) : nativeAspect;
			const float baseWidth = static_cast<float>(srcW);
			const float baseHeight = baseWidth / targetAspect;
			if (integerScale) {
				const int scale = std::max(1, std::min(static_cast<int>(w / baseWidth), static_cast<int>(h / baseHeight)));
				vpWidth = baseWidth * static_cast<float>(scale);
				vpHeight = baseHeight * static_cast<float>(scale);
			} else if (w / h > targetAspect) {
				vpHeight = h;
				vpWidth = vpHeight * targetAspect;
			} else {
				vpWidth = w;
				vpHeight = vpWidth / targetAspect;
			}
		}

		// Map the active source rectangle onto the centred presentation box,
		// then extrapolate the full source texture draw rectangle around it.
		const float vpLeft = (w - vpWidth) * 0.5f;
		const float vpTop = (h - vpHeight) * 0.5f;
		const float scaleX = vpWidth / static_cast<float>(srcW);
		const float scaleY = vpHeight / static_cast<float>(srcH);
		PresentViewport out;
		out.x = vpLeft - static_cast<float>(srcX) * scaleX;
		out.y = vpTop - static_cast<float>(srcY) * scaleY;
		out.width = static_cast<float>(texW) * scaleX;
		out.height = static_cast<float>(texH) * scaleY;
		return out;
	}

} // namespace RetroRecomp
