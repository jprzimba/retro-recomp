// smsprobe - headless Sega Master System diagnostic tool.
// Loads a .sms image, runs N frames and writes the VDP display to a 24-bit
// BMP. Used to gather compatibility evidence for the experimental SMS core.
#include "core/mastersystem/machine.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {
	void writeBmp(const char* path, const std::vector<u32>& rgba, int w, int h) {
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
		f.write(reinterpret_cast<const char*>(hdr), 54);
		std::vector<u8> row(static_cast<size_t>(pad), 0);
		for (int y = h - 1; y >= 0; --y) {
			for (int x = 0; x < w; ++x) {
				const u32 c = rgba[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
				row[static_cast<size_t>(x * 3 + 0)] = static_cast<u8>(c & 0xFF);
				row[static_cast<size_t>(x * 3 + 1)] = static_cast<u8>((c >> 8) & 0xFF);
				row[static_cast<size_t>(x * 3 + 2)] = static_cast<u8>((c >> 16) & 0xFF);
			}
			f.write(reinterpret_cast<const char*>(row.data()), pad);
		}
	}
} // namespace

int main(int argc, char** argv) {
	if (argc < 4) {
		std::fprintf(stderr, "usage: smsprobe rom.sms frames out.bmp\n");
		return 2;
	}
	const char* romPath = argv[1];
	const int frames = std::atoi(argv[2]);
	const char* outPath = argv[3];

	SmsMachine machine;
	std::string error;
	if (!machine.loadRom(romPath, &error)) {
		std::fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}
	const auto& info = machine.rom().info();
	std::printf("ROM: %s size=%u header=%d region=%s declared=%u codemasters=%d\n",
		info.fileName.c_str(), info.romSize, info.hasHeader ? 1 : 0, info.regionName.c_str(),
		info.declaredSize, info.codemasters ? 1 : 0);
	std::printf("bus[0000]=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X mapper=%02X %02X %02X %02X\n",
		machine.bus().read(0x0000), machine.bus().read(0x0001), machine.bus().read(0x0002), machine.bus().read(0x0003),
		machine.bus().read(0x0004), machine.bus().read(0x0005), machine.bus().read(0x0006), machine.bus().read(0x0007),
		machine.bus().read(0x0008), machine.bus().read(0x0009), machine.bus().read(0x000A), machine.bus().read(0x000B),
		machine.bus().read(0x000C), machine.bus().read(0x000D), machine.bus().read(0x000E), machine.bus().read(0x000F),
		machine.bus().mapperRegisters()[0], machine.bus().mapperRegisters()[1],
		machine.bus().mapperRegisters()[2], machine.bus().mapperRegisters()[3]);

	std::vector<s16> audio(4096 * 2);
	u64 audioFrames = 0;
	double audioSumSq = 0.0;
	int audioPeak = 0;
	for (int frame = 0; frame < frames; ++frame) {
		machine.runFrame();
		for (;;) {
			const u32 got = machine.audioMixer().pull(audio.data(), 4096, false);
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
			std::printf("frame %d pc=%04X sp=%04X vdp=%02X%02X%02X%02X line=%d\n", frame,
				machine.cpu().pc(), machine.cpu().sp(),
				machine.vdp().registers()[0], machine.vdp().registers()[1],
				machine.vdp().registers()[2], machine.vdp().registers()[4],
				machine.vdp().currentLine());
		}
	}
	const double audioRms = audioFrames > 0 ? std::sqrt(audioSumSq / static_cast<double>(audioFrames * 2)) : 0.0;
	std::printf("audio frames=%llu rms=%.2f peak=%d\n",
		static_cast<unsigned long long>(audioFrames), audioRms, audioPeak);
	{
		std::string cram;
		for (u32 i = 0; i < 32; ++i) {
			char buf[8];
			std::snprintf(buf, sizeof buf, "%02X ", machine.vdp().cram()[i]);
			cram += buf;
		}
		std::printf("CRAM: %s\n", cram.c_str());
		std::string nt;
		for (u32 i = 0; i < 8; ++i) {
			const u32 addr = (static_cast<u32>(machine.vdp().registers()[2] & 0x0E) << 10) + i * 2;
			char buf[16];
			std::snprintf(buf, sizeof buf, "%04X ", static_cast<u16>(machine.vdp().vram()[addr] | (machine.vdp().vram()[addr + 1] << 8)));
			nt += buf;
		}
		std::printf("name table: %s\n", nt.c_str());
		std::string sat;
		const u32 satBase = static_cast<u32>(machine.vdp().registers()[5] & 0x7E) << 7;
		for (u32 i = 0; i < 8; ++i) {
			char buf[8];
			std::snprintf(buf, sizeof buf, "%02X ", machine.vdp().vram()[satBase + i]);
			sat += buf;
		}
		std::printf("SAT y: %s\n", sat.c_str());
	}
	{
		const auto &pcs = machine.cpu().recentPcs();
		std::string trail;
		const size_t start = 0;
		for (size_t i = start; i < pcs.size(); ++i) {
			char buf[8];
			std::snprintf(buf, sizeof buf, "%04X ", pcs[i]);
			trail += buf;
		}
		std::printf("recent PCs: %s\n", trail.c_str());
	}
	std::vector<u32> rgba;
	int w = 0, h = 0;
	machine.renderFrame(rgba, w, h);
	writeBmp(outPath, rgba, w, h);
	std::printf("saved %s %dx%d\n", outPath, w, h);
	return 0;
}
