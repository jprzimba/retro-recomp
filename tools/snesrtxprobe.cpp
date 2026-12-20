// Diagnostic: run a SNES ROM headlessly to a target frame, render the final
// frames through the D3D12/DXR/DLSS renderer into a hidden window, capture the
// final target and write a BMP. Used to inspect real-game RTX/DLSS output
// without screen capture. Not part of ctest.
#include "common/game_settings.h"
#include "common/log.h"
#include "common/paths.h"
#include "renderer/d3d12_rtx_renderer.h"
#include "core/snes/machine.h"
#include "core/snes/rom.h"

#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {
	void writeBmp(const std::string &path, const std::vector<u32> &rgba, int width, int height) {
		const int padded = (width * 3 + 3) & ~3;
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
				row[static_cast<size_t>(x) * 3 + 0] = static_cast<u8>((v >> 16) & 0xFF);
				row[static_cast<size_t>(x) * 3 + 1] = static_cast<u8>((v >> 8) & 0xFF);
				row[static_cast<size_t>(x) * 3 + 2] = static_cast<u8>(v & 0xFF);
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
		if (v == L"ultra") return DlssMode::UltraPerformance;
		if (v == L"dlaa") return DlssMode::Dlaa;
		return DlssMode::Quality;
	}
} // namespace

int wmain(int argc, wchar_t **argv) {
	if (argc < 3) {
		std::fprintf(stderr, "Usage: snesrtxprobe <rom> <frames> [--enhanced] [--dlss mode] [--out file.bmp] [--width W --height H] [--history N]\n");
		return 2;
	}
	const std::string romPath = toUtf8(argv[1]);
	const int targetFrame = std::max(1, static_cast<int>(std::wcstol(argv[2], nullptr, 10)));
	GraphicsProfile profile = GraphicsProfile::RtxRemastered;
	DlssMode dlss = DlssMode::Quality;
	std::string outPath = "snes_rtx_probe.bmp";
	int width = 1280;
	int height = 720;
	int history = 6;
	for (int i = 3; i < argc; ++i) {
		const std::wstring arg = argv[i];
		if (arg == L"--enhanced") profile = GraphicsProfile::Enhanced;
		else if (arg == L"--dlss" && i + 1 < argc) dlss = parseDlss(argv[++i]);
		else if (arg == L"--out" && i + 1 < argc) outPath = toUtf8(argv[++i]);
		else if (arg == L"--width" && i + 1 < argc) width = std::max(640, static_cast<int>(std::wcstol(argv[++i], nullptr, 10)));
		else if (arg == L"--height" && i + 1 < argc) height = std::max(360, static_cast<int>(std::wcstol(argv[++i], nullptr, 10)));
		else if (arg == L"--history" && i + 1 < argc) history = std::max(1, static_cast<int>(std::wcstol(argv[++i], nullptr, 10)));
	}

	Log::instance().setSink([](LogLevel level, const std::string &line) {
		if (level != LogLevel::Debug) {
			std::fprintf(stderr, "%s\n", line.c_str());
		}
	});

	SnesRom rom;
	if (!rom.load(romPath)) {
		std::fprintf(stderr, "snesrtxprobe: cannot load ROM %s\n", romPath.c_str());
		return 1;
	}
	SnesMachine machine;
	if (!machine.loadRom(rom)) {
		std::fprintf(stderr, "snesrtxprobe: cannot map ROM\n");
		return 1;
	}

	WNDCLASSEXW wc {};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = DefWindowProcW;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.lpszClassName = L"RetroRecompSnesRtxProbe";
	RegisterClassExW(&wc);
	HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"snesrtxprobe", WS_OVERLAPPEDWINDOW, 0, 0, width, height, nullptr, nullptr, wc.hInstance, nullptr);
	if (!hwnd) {
		return 1;
	}

	const bool requestRt = profile == GraphicsProfile::RtxRemastered;
	const int dlssMode = static_cast<int>(dlss);
	const int renderStart = std::max(0, targetFrame - history);
	std::vector<u32> stage(static_cast<size_t>(320) * SnesFramebuffer::kHeight, 0xFF050508u);
	D3D12RtxRenderer renderer;
	bool initialized = false;
	for (int frame = 0; frame < targetFrame; ++frame) {
		machine.runFrame(0, 0);
		if (frame < renderStart) {
			continue;
		}
		if (!initialized) {
			if (!renderer.init(hwnd, width, height, false, requestRt, dlssMode)) {
				std::fprintf(stderr, "snesrtxprobe: D3D12 init failed\n");
				DestroyWindow(hwnd);
				return 3;
			}
			initialized = true;
		}
		const SnesFramebuffer &fb = machine.framebuffer();
		for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
			std::memcpy(stage.data() + static_cast<size_t>(y) * 320 + 32,
				fb.data() + static_cast<size_t>(y) * SnesFramebuffer::kWidth, SnesFramebuffer::kWidth * sizeof(u32));
		}
		renderer.upload(stage.data(), 320, SnesFramebuffer::kHeight, &fb.scene, 32, 0);
		if (!renderer.present(false, true, false, false, width, height, 0, SnesFramebuffer::kWidth, fb.activeTop, fb.activeHeight())) {
			std::fprintf(stderr, "snesrtxprobe: present failed at frame %d\n", frame);
			renderer.shutdown();
			DestroyWindow(hwnd);
			return 4;
		}
	}
	if (!initialized) {
		std::fprintf(stderr, "snesrtxprobe: no frames rendered\n");
		DestroyWindow(hwnd);
		return 5;
	}
	std::vector<u32> captured;
	int capW = 0;
	int capH = 0;
	if (!renderer.captureLastFrame(captured, capW, capH)) {
		std::fprintf(stderr, "snesrtxprobe: capture failed\n");
		renderer.shutdown();
		DestroyWindow(hwnd);
		return 6;
	}
	writeBmp(outPath, captured, capW, capH);
	std::printf("snesrtxprobe: status=%s\n", renderer.statusText().c_str());
	std::printf("snesrtxprobe: raytracing=%d dlss=%d render=%dx%d output=%dx%d frame=%d out=%s\n",
		renderer.rayTracingActive() ? 1 : 0, renderer.dlssActive() ? 1 : 0,
		renderer.renderWidth(), renderer.renderHeight(), width, height, targetFrame, outPath.c_str());
	renderer.shutdown();
	DestroyWindow(hwnd);
	return 0;
}
