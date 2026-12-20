#include "renderer/game_renderer.h"
#include "common/log.h"
#include <cwchar>
#include <utility>

namespace RetroRecomp {

	void GameRenderer::shutdownBackend() {
		if (d3d11Active_) {
			d3d11_.shutdown();
			d3d11Active_ = false;
		}
		if (d3d12Active_) {
			d3d12_.shutdown();
			d3d12Active_ = false;
		}
	}

	bool GameRenderer::init(HWND hwnd, int width, int height, bool vsync, GraphicsProfile profile, DlssMode dlssMode) {
		shutdownBackend();
		hwnd_ = hwnd;
		width_ = width;
		height_ = height;
		vsync_ = vsync;
		profile_ = profile;
		dlssMode_ = dlssMode;

		if (profile_ != GraphicsProfile::Classic) {
			const bool requestRayTracing = profile_ == GraphicsProfile::RtxRemastered;
			if (d3d12_.init(hwnd, width, height, vsync, requestRayTracing, static_cast<int>(dlssMode_))) {
				d3d12Active_ = true;
				logInfo("Graphics profile: %s", d3d12_.statusText().c_str());
				return true;
			}
			logWarn("D3D12 renderer unavailable for %s; falling back to D3D11 Classic",
				profile_ == GraphicsProfile::RtxRemastered ? "RTX Remastered" : "Enhanced");
		}

		if (!d3d11_.init(hwnd, width, height, vsync)) {
			logError("D3D11 renderer initialization failed");
			return false;
		}
		d3d11Active_ = true;
		logInfo("Graphics profile: %s (D3D11 Classic)",
			profile_ == GraphicsProfile::Classic ? "Classic" : "fallback");
		return true;
	}

	void GameRenderer::shutdown() {
		shutdownBackend();
		hwnd_ = nullptr;
	}

	bool GameRenderer::resize(int width, int height) {
		if (width <= 0 || height <= 0) {
			return true;
		}
		width_ = width;
		height_ = height;
		if (d3d12Active_) {
			return d3d12_.resize(width, height);
		}
		if (d3d11Active_) {
			return d3d11_.resize(width, height);
		}
		return false;
	}

	bool GameRenderer::upload(const u32 *pixels, int width, int height, const SceneMetadata *scene, int sceneOffsetX, int sceneOffsetY) {
		if (d3d12Active_) {
			return d3d12_.upload(pixels, width, height, scene, sceneOffsetX, sceneOffsetY);
		}
		if (d3d11Active_) {
			return d3d11_.upload(pixels, width, height);
		}
		return false;
	}

	bool GameRenderer::present(bool vsync, bool integerScale, bool wideScreen, bool fillWindow, int windowWidth, int windowHeight, int antiAliasing, bool bloom, bool crt, bool sharpen, int srcWidth, int srcTop, int srcHeight) {
		if (d3d12Active_) {
			return d3d12_.present(vsync, integerScale, wideScreen, fillWindow, windowWidth, windowHeight, antiAliasing, srcWidth, srcTop, srcHeight);
		}
		if (d3d11Active_) {
			d3d11_.present(vsync, integerScale, wideScreen, fillWindow, windowWidth, windowHeight, antiAliasing, bloom, crt, sharpen, srcWidth, srcTop, srcHeight);
			return true;
		}
		return false;
	}

	bool GameRenderer::fullscreen(bool enabled) {
		fullscreen_ = enabled;
		if (d3d12Active_) {
			return d3d12_.fullscreen(enabled);
		}
		if (d3d11Active_) {
			return d3d11_.fullscreen(enabled);
		}
		return false;
	}

	bool GameRenderer::setProfile(GraphicsProfile profile, DlssMode dlssMode) {
		const bool profileChanged = profile != profile_;
		const bool dlssChanged = dlssMode != dlssMode_;
		if (!profileChanged && !dlssChanged) {
			return true;
		}
		if (!profileChanged && profile_ == GraphicsProfile::Classic) {
			dlssMode_ = dlssMode;
			return true;
		}
		const GraphicsProfile previousProfile = profile_;
		const DlssMode previousDlss = dlssMode_;
		const bool wasFullscreen = fullscreen_;
		if (wasFullscreen) {
			fullscreen(false);
		}
		if (init(hwnd_, width_, height_, vsync_, profile, dlssMode)) {
			if (wasFullscreen) {
				fullscreen(true);
			}
			return true;
		}
		logError("Renderer: could not switch to %s; restoring %s",
			graphicsProfileName(profile), graphicsProfileName(previousProfile));
		// Keep the previous backend alive if the new one cannot be created so
		// the game never ends up without a presenting renderer.
		if (init(hwnd_, width_, height_, vsync_, previousProfile, previousDlss)) {
			if (wasFullscreen) {
				fullscreen(true);
			}
		}
		return false;
	}

	bool GameRenderer::valid() const {
		return d3d11Active_ ? d3d11_.valid() : (d3d12Active_ && d3d12_.valid());
	}

	std::string GameRenderer::statusText() const {
		if (d3d12Active_) {
			return d3d12_.statusText();
		}
		if (d3d11Active_) {
			return "Classic (D3D11)";
		}
		return "uninitialized";
	}

	std::wstring GameRenderer::resolutionLabel(int sourceWidth, int sourceHeight) const {
		wchar_t buf[160] {};
		const int outW = width_;
		const int outH = height_;
		if (d3d12Active_ && d3d12_.dlssActive()) {
			std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%dx%d -> %dx%d (DLSS %dx%d)",
				sourceWidth, sourceHeight, outW, outH, d3d12_.renderWidth(), d3d12_.renderHeight());
		} else if (d3d12Active_) {
			std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%dx%d -> %dx%d (%ls)",
				sourceWidth, sourceHeight, outW, outH, d3d12_.rayTracingActive() ? L"DXR" : L"Enhanced");
		} else if (d3d11Active_) {
			std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%dx%d -> %dx%d (Classic)",
				sourceWidth, sourceHeight, outW, outH);
		} else {
			std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%dx%d", sourceWidth, sourceHeight);
		}
		return buf;
	}

} // namespace RetroRecomp
