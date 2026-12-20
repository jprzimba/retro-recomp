// psxprobe - headless PlayStation diagnostic tool.
// Boots a PSX disc image with a 512 KiB BIOS, runs N frames and writes the
// current GPU display to a 24-bit BMP. Used to gather compatibility evidence
// and compare frames against ePSXe/Snes9x-style reference captures.
#include "core/psx/machine.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {
	void writeBmp(const char *path, const std::vector<u32> &rgba, int w, int h) {
		std::ofstream f(path, std::ios::binary);
		if (!f) {
			return;
		}
		const int pad = (w * 3 + 3) & ~3;
		const int dataSize = pad * h;
		unsigned char hdr[54] = {};
		hdr[0] = 'B';
		hdr[1] = 'M';
		const u32 fileSize = 54u + static_cast<u32>(dataSize);
		std::memcpy(hdr + 2, &fileSize, 4);
		const u32 offset = 54;
		std::memcpy(hdr + 10, &offset, 4);
		const u32 infoSize = 40;
		std::memcpy(hdr + 14, &infoSize, 4);
		const s32 ww = w;
		const s32 hh = h;
		std::memcpy(hdr + 18, &ww, 4);
		std::memcpy(hdr + 22, &hh, 4);
		const u16 planes = 1;
		const u16 bpp = 24;
		std::memcpy(hdr + 26, &planes, 2);
		std::memcpy(hdr + 28, &bpp, 2);
		std::memcpy(hdr + 34, &dataSize, 4);
		f.write(reinterpret_cast<const char *>(hdr), 54);
		std::vector<u8> row(static_cast<size_t>(pad), 0);
		for (int y = h - 1; y >= 0; --y) {
			for (int x = 0; x < w; ++x) {
				const u32 c = rgba[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
				row[static_cast<size_t>(x * 3 + 0)] = static_cast<u8>(c & 0xFF);
				row[static_cast<size_t>(x * 3 + 1)] = static_cast<u8>((c >> 8) & 0xFF);
				row[static_cast<size_t>(x * 3 + 2)] = static_cast<u8>((c >> 16) & 0xFF);
			}
			f.write(reinterpret_cast<const char *>(row.data()), pad);
		}
	}
}

int main(int argc, char **argv) {
	if (argc < 5) {
		std::fprintf(stderr, "usage: psxprobe bios cdimage frames out.bmp\n");
		return 2;
	}
	const char *biosPath = argv[1];
	const char *cdPath = argv[2];
	const int frames = std::atoi(argv[3]);
	const char *outPath = argv[4];
	PsxMachine machine;
	std::string error;
	if (!machine.init(biosPath, cdPath, &error)) {
		std::fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}
	std::vector<s16> audio(2048 * 2);
	u64 audioFrames = 0;
	double audioSumSq = 0.0;
	int audioPeak = 0;
	for (int frame = 0; frame < frames; ++frame) {
		machine.runFrame();
		for (;;) {
			const u32 got = machine.audioMixer().pull(audio.data(), 2048, false);
			if (got == 0) {
				break;
			}
			for (u32 i = 0; i < got * 2; ++i) {
				const int v = audio[i];
				audioSumSq += static_cast<double>(v) * v;
				if (v > audioPeak) {
					audioPeak = v;
				} else if (-v > audioPeak) {
					audioPeak = -v;
				}
			}
			audioFrames += got;
		}
		if ((frame % 30) == 0 || frame + 1 == frames) {
			const auto res = machine.gpu().get_resolution();
			std::printf("frame %d pc=%08X res=%ux%u disp=%u,%u\n", frame,
				machine.cpu().current_pc(), res.width, res.height,
				machine.gpu().displayArea().x, machine.gpu().displayArea().y);
		}
	}
	const double audioRms = audioFrames > 0 ? std::sqrt(audioSumSq / static_cast<double>(audioFrames * 2)) : 0.0;
	std::printf("audio frames=%llu generated=%llu rms=%.2f peak=%d blocks=%zu jit_blocks=%zu jit_failures=%llu\n",
		static_cast<unsigned long long>(audioFrames),
		static_cast<unsigned long long>(machine.audioFramesGenerated()),
		audioRms, audioPeak, machine.jit().blocks().size(),
		static_cast<size_t>(machine.jitStats().blocksCompiled),
		static_cast<unsigned long long>(machine.jitStats().compileFailures));
	std::vector<u32> rgba;
	int w = 0, h = 0;
	machine.renderFrame(rgba, w, h);
	writeBmp(outPath, rgba, w, h);
	std::printf("saved %s %dx%d\n", outPath, w, h);
	return 0;
}
