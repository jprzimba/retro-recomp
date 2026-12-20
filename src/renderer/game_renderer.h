#pragma once
// Shared presentation facade used by both game hosts. Classic keeps the
// existing D3D11 pixel-art renderer; Enhanced / RTX Remastered prefer the new
// D3D12 + DXR + DLSS renderer and fall back to D3D11 when the required device
// path is unavailable.
#include "common/game_settings.h"
#include "common/scene_metadata.h"
#include "renderer/d3d11_renderer.h"
#include "renderer/d3d12_rtx_renderer.h"
#include <string>

namespace RetroRecomp {

	class GameRenderer {
	public:
		bool init(HWND hwnd, int width, int height, bool vsync, GraphicsProfile profile, DlssMode dlssMode = DlssMode::Auto);
		void shutdown();
		bool resize(int width, int height);
		bool upload(const u32* pixels, int width, int height, const SceneMetadata* scene = nullptr, int sceneOffsetX = 0, int sceneOffsetY = 0);
		bool present(bool vsync, bool integerScale, bool wideScreen, bool fillWindow, int windowWidth, int windowHeight, int antiAliasing, bool bloom, bool crt, bool sharpen, int srcWidth = 320, int srcTop = 0, int srcHeight = 224);
		bool fullscreen(bool enabled);
		bool setProfile(GraphicsProfile profile, DlssMode dlssMode);

		bool valid() const;
		int outputWidth() const {
			return width_;
		}
		int outputHeight() const {
			return height_;
		}
		int renderWidth() const {
			return d3d12Active_ ? d3d12_.renderWidth() : width_;
		}
		int renderHeight() const {
			return d3d12Active_ ? d3d12_.renderHeight() : height_;
		}
		bool usingD3D12() const {
			return d3d12Active_;
		}
		bool rayTracingActive() const {
			return d3d12Active_ && d3d12_.rayTracingActive();
		}
		bool dlssActive() const {
			return d3d12Active_ && d3d12_.dlssActive();
		}
		std::string statusText() const;
		// Human-readable source -> output resolution label for the window
		// title, making the actual presentation size and DLSS internal render
		// resolution visible.
		std::wstring resolutionLabel(int sourceWidth, int sourceHeight) const;

	private:
		void shutdownBackend();

		HWND hwnd_ = nullptr;
		int width_ = 0;
		int height_ = 0;
		bool vsync_ = true;
		GraphicsProfile profile_ = GraphicsProfile::Classic;
		DlssMode dlssMode_ = DlssMode::Auto;
		bool d3d11Active_ = false;
		bool d3d12Active_ = false;
		bool fullscreen_ = false;
		D3D11Renderer d3d11_;
		D3D12RtxRenderer d3d12_;
	};

} // namespace RetroRecomp
