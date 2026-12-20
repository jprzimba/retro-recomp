// Offscreen/manual diagnostic for the D3D12/DXR/DLSS renderer.
//
// Creates a hidden window, renders a synthetic layered scene carrying real
// SceneMetadata (layer/depth/coverage/motion), saves the result as a BMP and
// prints the active backend status. Not part of ctest because it requires a
// DXR-capable GPU and the downloaded NVIDIA DLSS runtime.
#include "common/game_settings.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/scene_metadata.h"
#include "renderer/d3d12_rtx_renderer.h"
#include "renderer/game_renderer.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;

namespace {
	void putPixel(std::vector<u32> &pixels, int x, int y, u32 color) {
		if (x >= 0 && x < 320 && y >= 0 && y < 224) {
			pixels[static_cast<size_t>(y) * 320 + x] = color;
		}
	}

	void setScene(SceneMetadata &scene, int x, int y, SceneLayer layer, u8 depth, u8 layers, u8 flags, s16 mx, s16 my) {
		if (x >= 0 && x < 320 && y >= 0 && y < 224) {
			ScenePixel &p = scene.at(x, y);
			p.layer = static_cast<u8>(layer);
			p.depth = depth;
			p.layers = layers;
			p.flags = flags;
			p.motionX = mx;
			p.motionY = my;
		}
	}

	// Synthetic 2.5D test scene: sky backdrop, distant hills (Layer0), a
	// scrolling mid platform (Layer1) and a raised object (Object layer).
	void buildScene(std::vector<u32> &pixels, SceneMetadata &scene, int frame) {
		pixels.assign(320 * 224, 0xFF302010u);
		scene.reset(320, 224);
		for (int y = 0; y < 224; ++y) {
			for (int x = 0; x < 320; ++x) {
				const u8 r = static_cast<u8>(30 + y / 3);
				const u8 g = static_cast<u8>(50 + y / 4);
				const u8 b = static_cast<u8>(120 + (x * 60) / 320);
				putPixel(pixels, x, y, 0xFF000000u | (static_cast<u32>(r) << 16) | (static_cast<u32>(g) << 8) | b);
			}
		}
		const u8 bgLayers = static_cast<u8>(sceneLayerBit(SceneLayer::Backdrop) | sceneLayerBit(SceneLayer::Layer0) | sceneLayerBit(SceneLayer::Layer1));
		for (int x = 0; x < 320; ++x) {
			const int hill = 150 + static_cast<int>(18.0f * std::sin(static_cast<float>(x + 20) * 0.04f));
			for (int y = hill; y < 224; ++y) {
				u32 color = 0xFF2E7D32u;
				if (((x / 8 + y / 8) & 1) != 0) {
					color = 0xFF1B5E20u;
				}
				putPixel(pixels, x, y, color);
				setScene(scene, x, y, SceneLayer::Layer0, 190, bgLayers, SceneFlags::Opaque, 0, 0);
			}
		}
		const int scroll = (frame * 4) % 40;
		for (int x = 0; x < 320; ++x) {
			const int px = (x + scroll) % 80;
			if (px < 4) {
				continue;
			}
			for (int y = 170; y < 196; ++y) {
				const u32 color = ((px / 8) & 1) ? 0xFF6D4C41u : 0xFF8D6E63u;
				putPixel(pixels, x, y, color);
				setScene(scene, x, y, SceneLayer::Layer1, 130, bgLayers, SceneFlags::Opaque, -4, 0);
			}
		}
		const int cx = 160 + static_cast<int>(45.0f * std::cos(static_cast<float>(frame) * 0.4f));
		const int cy = 120 + static_cast<int>(12.0f * std::sin(static_cast<float>(frame) * 0.5f));
		const u8 objLayers = static_cast<u8>(sceneLayerBit(SceneLayer::Backdrop) | sceneLayerBit(SceneLayer::Layer0) | sceneLayerBit(SceneLayer::Layer1) | sceneLayerBit(SceneLayer::Object));
		for (int dy = -30; dy <= 30; ++dy) {
			for (int dx = -24; dx <= 24; ++dx) {
				if ((dx * dx) / (24.0f * 24.0f) + (dy * dy) / (30.0f * 30.0f) > 1.0f) {
					continue;
				}
				u32 color = ((dx + dy) & 4) ? 0xFFFFB300u : 0xFFE65100u;
				if (dx > 6 && dx < 18 && dy > -16 && dy < -6) {
					color = 0xFF212121u; // eye/detail for visible relief
				}
				putPixel(pixels, cx + dx, cy + dy, color);
				setScene(scene, cx + dx, cy + dy, SceneLayer::Object, 60, objLayers, SceneFlags::Opaque, 0, 0);
			}
		}
	}

	void writeBmp(const std::string &path, const std::vector<u32> &rgba, int width, int height) {
		const int rowBytes = width * 3;
		const int padded = (rowBytes + 3) & ~3;
		const int dataSize = padded * height;
		std::ofstream f(toWide(path), std::ios::binary | std::ios::trunc);
		if (!f) {
			return;
		}
		u8 header[54] {};
		header[0] = 'B';
		header[1] = 'M';
		const u32 fileSize = 54 + static_cast<u32>(dataSize);
		std::memcpy(header + 2, &fileSize, 4);
		const u32 offset = 54;
		std::memcpy(header + 10, &offset, 4);
		const u32 infoSize = 40;
		std::memcpy(header + 14, &infoSize, 4);
		const s32 w = width;
		const s32 h = height;
		std::memcpy(header + 18, &w, 4);
		std::memcpy(header + 22, &h, 4);
		const u16 planes = 1;
		const u16 bpp = 24;
		std::memcpy(header + 26, &planes, 2);
		std::memcpy(header + 28, &bpp, 2);
		std::memcpy(header + 34, &dataSize, 4);
		f.write(reinterpret_cast<const char *>(header), 54);
		std::vector<u8> row(static_cast<size_t>(padded), 0);
		for (int y = height - 1; y >= 0; --y) {
			for (int x = 0; x < width; ++x) {
				const u32 v = rgba[static_cast<size_t>(y) * width + x];
				// Raw RGBA8 readback is R,G,B,A in little-endian u32; BMP wants B,G,R.
				const u8 r = static_cast<u8>(v & 0xFF);
				const u8 g = static_cast<u8>((v >> 8) & 0xFF);
				const u8 b = static_cast<u8>((v >> 16) & 0xFF);
				row[static_cast<size_t>(x) * 3 + 0] = b;
				row[static_cast<size_t>(x) * 3 + 1] = g;
				row[static_cast<size_t>(x) * 3 + 2] = r;
			}
			f.write(reinterpret_cast<const char *>(row.data()), padded);
		}
	}

	DlssMode parseDlss(const std::wstring &v) {
		if (v == L"off") return DlssMode::Off;
		if (v == L"auto") return DlssMode::Auto;
		if (v == L"quality") return DlssMode::Quality;
		if (v == L"balanced") return DlssMode::Balanced;
		if (v == L"performance") return DlssMode::Performance;
		if (v == L"ultra" || v == L"ultraperformance") return DlssMode::UltraPerformance;
		if (v == L"dlaa") return DlssMode::Dlaa;
		return DlssMode::Auto;
	}
} // namespace

int wmain(int argc, wchar_t **argv) {
	GraphicsProfile profile = GraphicsProfile::RtxRemastered;
	DlssMode dlss = DlssMode::Auto;
	int width = 1280;
	int height = 720;
	int frames = 8;
	bool switchTest = false;
	std::string outPath = "rtx_probe.bmp";
	for (int i = 1; i < argc; ++i) {
		const std::wstring arg = argv[i];
		if (arg == L"--switch-test") {
			switchTest = true;
		} else if (arg == L"--enhanced") {
			profile = GraphicsProfile::Enhanced;
		} else if (arg == L"--dlss" && i + 1 < argc) {
			dlss = parseDlss(argv[++i]);
		} else if (arg == L"--out" && i + 1 < argc) {
			outPath = toUtf8(argv[++i]);
		} else if (arg == L"--width" && i + 1 < argc) {
			width = std::max(640, static_cast<int>(std::wcstol(argv[++i], nullptr, 10)));
		} else if (arg == L"--height" && i + 1 < argc) {
			height = std::max(360, static_cast<int>(std::wcstol(argv[++i], nullptr, 10)));
		} else if (arg == L"--frames" && i + 1 < argc) {
			frames = std::max(1, static_cast<int>(std::wcstol(argv[++i], nullptr, 10)));
		}
	}

	Log::instance().setSink([](LogLevel level, const std::string &line) {
		if (level != LogLevel::Debug) {
			std::fprintf(stderr, "%s\n", line.c_str());
		}
	});

	WNDCLASSEXW wc {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = DefWindowProcW;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.lpszClassName = L"RetroRecompRtxProbe";
	RegisterClassExW(&wc);
	HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"rtxprobe", WS_OVERLAPPEDWINDOW, 0, 0, width, height, nullptr, nullptr, wc.hInstance, nullptr);
	if (!hwnd) {
		std::fprintf(stderr, "rtxprobe: CreateWindow failed\n");
		return 1;
	}

	// Direct D3D12 instance so the probe can verify actual DXR/DLSS output
	// pixels through captureLastFrame.
	std::vector<u32> pixels;
	SceneMetadata scene;
	pixels.reserve(320 * 224);
	if (switchTest) {
		GameRenderer renderer;
		if (!renderer.init(hwnd, width, height, false, GraphicsProfile::RtxRemastered, dlss)) {
			std::fprintf(stderr, "rtxprobe: initial GameRenderer init failed\n");
			DestroyWindow(hwnd);
			return 10;
		}
		for (int frame = 0; frame < 2; ++frame) {
			buildScene(pixels, scene, frame);
			renderer.upload(pixels.data(), 320, 224, &scene, 0, 0);
			if (!renderer.present(false, false, false, false, width, height, 0, false, false, false, 320, 0, 224)) {
				std::fprintf(stderr, "rtxprobe: initial present failed\n");
				renderer.shutdown();
				DestroyWindow(hwnd);
				return 11;
			}
		}
		std::printf("rtxprobe switch: before=%s valid=%d\n", renderer.statusText().c_str(), renderer.valid() ? 1 : 0);
		const bool switched = renderer.setProfile(GraphicsProfile::Classic, DlssMode::Auto);
		std::printf("rtxprobe switch: setProfile=%d after=%s valid=%d d3d12=%d\n", switched ? 1 : 0, renderer.statusText().c_str(), renderer.valid() ? 1 : 0, renderer.usingD3D12() ? 1 : 0);
		for (int frame = 0; frame < 2; ++frame) {
			buildScene(pixels, scene, frame);
			renderer.upload(pixels.data(), 320, 224, &scene, 0, 0);
			const bool presented = renderer.present(false, false, false, false, width, height, 0, false, false, false, 320, 0, 224);
			std::printf("rtxprobe switch: classic frame %d present=%d\n", frame, presented ? 1 : 0);
		}
		const bool back = renderer.setProfile(GraphicsProfile::RtxRemastered, dlss);
		std::printf("rtxprobe switch: back=%d status=%s valid=%d\n", back ? 1 : 0, renderer.statusText().c_str(), renderer.valid() ? 1 : 0);
		renderer.shutdown();
		DestroyWindow(hwnd);
		return back ? 0 : 12;
	}
	D3D12RtxRenderer rtx;
	const bool requestedRt = profile == GraphicsProfile::RtxRemastered;
	if (!rtx.init(hwnd, width, height, false, requestedRt, static_cast<int>(dlss))) {
		std::fprintf(stderr, "rtxprobe: D3D12 renderer init failed\n");
		DestroyWindow(hwnd);
		return 4;
	}
	for (int frame = 0; frame < frames; ++frame) {
		buildScene(pixels, scene, frame);
		rtx.upload(pixels.data(), 320, 224, &scene, 0, 0);
		if (!rtx.present(false, false, false, false, width, height, 0, 320, 0, 224)) {
			std::fprintf(stderr, "rtxprobe: D3D12 present failed at frame %d\n", frame);
			rtx.shutdown();
			DestroyWindow(hwnd);
			return 5;
		}
	}
		std::vector<u32> captured;
		int capW = 0;
		int capH = 0;
	if (!rtx.captureLastFrame(captured, capW, capH)) {
		std::fprintf(stderr, "rtxprobe: capture failed\n");
		rtx.shutdown();
		DestroyWindow(hwnd);
		return 6;
	}
	if (!outPath.empty()) {
		writeBmp(outPath, captured, capW, capH);
	}
	std::printf("rtxprobe: backend=D3D12 status=%s\n", rtx.statusText().c_str());
	std::printf("rtxprobe: raytracing=%d dlss=%d render=%dx%d output=%dx%d\n",
		rtx.rayTracingActive() ? 1 : 0, rtx.dlssActive() ? 1 : 0,
		rtx.renderWidth(), rtx.renderHeight(), width, height);
	std::printf("rtxprobe: captured=%dx%d out=%s\n", capW, capH, outPath.c_str());
	rtx.shutdown();
	DestroyWindow(hwnd);
	return 0;
}
