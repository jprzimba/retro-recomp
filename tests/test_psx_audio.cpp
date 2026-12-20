#include "test_framework.h"
#include "core/psx/hardware/spu/spu.h"
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {
	void uploadBlock(spu::Spu &spu, u32 byteAddress, u8 header, u8 flags, u8 nibble) {
		u8 block[16] = {};
		block[0] = header;
		block[1] = flags;
		for (int i = 2; i < 16; ++i) {
			block[i] = static_cast<u8>((nibble << 4) | (nibble & 0x0F));
		}
		spu.writeReg(0x1A6, static_cast<u16>(byteAddress / 8));
		for (int i = 0; i < 16; i += 2) {
			const u16 word = static_cast<u16>(block[i]) | (static_cast<u16>(block[i + 1]) << 8);
			spu.writeReg(0x1A8, word);
		}
	}

	void configureVoice(spu::Spu &spu, u32 voice, u16 pitch, u16 volL, u16 volR, u16 adsrLow, u16 adsrHigh, u16 startAddress8) {
		const u32 base = voice * 0x10;
		spu.writeReg(base + 0, volL);
		spu.writeReg(base + 2, volR);
		spu.writeReg(base + 4, pitch);
		spu.writeReg(base + 6, startAddress8);
		spu.writeReg(base + 8, adsrLow);
		spu.writeReg(base + 10, adsrHigh);
	}

	int peakAbs(const std::vector<s16> &samples, size_t begin = 0, size_t end = ~size_t(0)) {
		int peak = 0;
		if (end > samples.size()) {
			end = samples.size();
		}
		for (size_t i = begin; i < end; ++i) {
			const int v = samples[i];
			if (v > peak) peak = v;
			if (-v > peak) peak = -v;
		}
		return peak;
	}
}

TEST(psx_spu_baseline_generates_audio_after_key_on) {
	spu::Spu spu;
	// One looping ADPCM block at address 0: shift=4, filter=0, flags=end+repeat,
	// nibbles = 1 (+256 per sample).
	u8 block[16] = {};
	block[0] = 0x04;
	block[1] = 0x03;
	for (int i = 2; i < 16; ++i) {
		block[i] = 0x11;
	}
	// Select transfer address 0 and upload the block through $1DA8.
	spu.writeReg(0x1A6, 0);
	for (int i = 0; i < 16; i += 2) {
		const u16 word = static_cast<u16>(block[i]) | (static_cast<u16>(block[i + 1]) << 8);
		spu.writeReg(0x1A8, word);
	}
	// Voice 0 configuration.
	spu.writeReg(0x000, 0x3FFF); // volume L
	spu.writeReg(0x002, 0x3FFF); // volume R
	spu.writeReg(0x004, 0x1000); // pitch 1.0
	spu.writeReg(0x006, 0);      // start address
	spu.writeReg(0x008, 0x000F); // sustain level 15
	spu.writeReg(0x00A, 0);      // ADSR high
	spu.writeReg(0x180, 0x3FFF); // main volume L
	spu.writeReg(0x182, 0x3FFF); // main volume R
	spu.writeReg(0x1AA, 0xC000); // SPU enable + unmute
	spu.writeReg(0x188, 0x0001); // key on voice 0

	// 200 output samples = 153600 system cycles.
	spu.step(768 * 200);
	std::vector<s16> samples(200 * 2);
	const u32 got = spu.takeSamples(samples.data(), 200);
	EXPECT_EQ(got, 200u);
	EXPECT_TRUE(peakAbs(samples) > 0);
}

TEST(psx_spu_is_silent_before_key_on) {
	spu::Spu spu;
	spu.writeReg(0x1AA, 0xC000);
	spu.step(768 * 32);
	std::vector<s16> samples(32 * 2);
	const u32 got = spu.takeSamples(samples.data(), 32);
	EXPECT_EQ(got, 32u);
	EXPECT_EQ(peakAbs(samples), 0);
}

TEST(psx_spu_mute_bit_gates_output) {
	spu::Spu spu;
	uploadBlock(spu, 0, 0x04, 0x03, 1);
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0x8000); // enable but bit14=0 mutes the SPU
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 64);
	std::vector<s16> samples(64 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 64), 64u);
	EXPECT_EQ(peakAbs(samples), 0);

	spu.writeReg(0x1AA, 0xC000); // unmute
	spu.step(768 * 64);
	EXPECT_EQ(spu.takeSamples(samples.data(), 64), 64u);
	EXPECT_TRUE(peakAbs(samples) > 0);
}

TEST(psx_spu_dma_write_and_read_advance_by_four_bytes) {
	spu::Spu spu;
	spu.writeReg(0x1A6, 1); // byte address 8
	spu.dmaWrite(0x44332211u);
	spu.dmaWrite(0xAABBCCDDu);
	const u8 *ram = spu.ram();
	EXPECT_EQ(ram[8], 0x11u);
	EXPECT_EQ(ram[9], 0x22u);
	EXPECT_EQ(ram[10], 0x33u);
	EXPECT_EQ(ram[11], 0x44u);
	EXPECT_EQ(ram[12], 0xDDu);
	EXPECT_EQ(ram[13], 0xCCu);
	EXPECT_EQ(ram[14], 0xBBu);
	EXPECT_EQ(ram[15], 0xAAu);

	spu.writeReg(0x1A6, 1);
	EXPECT_EQ(spu.dmaRead(), 0x44332211u);
	EXPECT_EQ(spu.dmaRead(), 0xAABBCCDDu);
}

TEST(psx_spu_32bit_fifo_write_does_not_touch_control) {
	spu::Spu spu;
	spu.writeReg(0x1AA, 0xC020); // DMA write transfer mode
	spu.writeReg(0x1A6, 0);
	spu.writeReg32(0x1A8, 0x44332211u);
	const u8 *ram = spu.ram();
	EXPECT_EQ(ram[0], 0x11u);
	EXPECT_EQ(ram[1], 0x22u);
	EXPECT_EQ(ram[2], 0x33u);
	EXPECT_EQ(ram[3], 0x44u);
	EXPECT_EQ(spu.readReg(0x1AA), 0xC020u);
}

TEST(psx_spu_key_on_halves_are_independent) {
	spu::Spu spu;
	uploadBlock(spu, 0, 0x04, 0x07, 1);
	// Slow linear attack so an accidental retrigger is easy to observe.
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x280F, 0x0010, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 100);
	const u16 envBefore = spu.readReg(0x00C);
	EXPECT_TRUE(envBefore > 100u && envBefore < 0x7FFFu);
	EXPECT_EQ(spu.voiceOnMask(), 1u);

	// Writing KON1=0 must not retrigger the low half (voice 0).
	spu.writeReg(0x18A, 0x0000);
	spu.step(768);
	const u16 envAfter = spu.readReg(0x00C);
	EXPECT_TRUE(envAfter > envBefore);
	EXPECT_EQ(spu.voiceOnMask(), 1u);

	// Key-on high only affects voices 16..23 and leaves voice 0 untouched.
	spu.writeReg(0x18A, 0x0001);
	EXPECT_EQ(spu.voiceOnMask(), 1u | (1u << 16));
	const u16 envAfterHigh = spu.readReg(0x00C);
	EXPECT_TRUE(envAfterHigh >= envAfter);
}

TEST(psx_spu_one_shot_end_flag_mutes_voice_and_sets_endx) {
	spu::Spu spu;
	// First block has Loop End without Repeat; a second loud block follows to
	// catch decoders that keep playing past a one-shot end.
	uploadBlock(spu, 0, 0x08, 0x01, 7);
	uploadBlock(spu, 16, 0x08, 0x00, 7);
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 200);
	std::vector<s16> samples(200 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 200), 200u);
	EXPECT_TRUE(peakAbs(samples, 0, 80) > 0);
	EXPECT_EQ(peakAbs(samples, 180 * 2, 200 * 2), 0);
	EXPECT_EQ(spu.readReg(0x19C) & 1u, 1u);
	EXPECT_EQ(spu.voiceOnMask() & 1u, 0u);

	// Key-on clears the corresponding ENDX bit.
	spu.writeReg(0x188, 0x0001);
	EXPECT_EQ(spu.readReg(0x19C) & 1u, 0u);
}

TEST(psx_spu_end_repeat_loops_without_stopping) {
	spu::Spu spu;
	uploadBlock(spu, 0, 0x08, 0x07, 7); // loop start + end + repeat
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 300);
	std::vector<s16> samples(300 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 300), 300u);
	EXPECT_TRUE(peakAbs(samples, 260 * 2, 300 * 2) > 0);
	EXPECT_TRUE((spu.voiceOnMask() & 1u) != 0);
	EXPECT_EQ(spu.readReg(0x19C) & 1u, 1u);
}

TEST(psx_spu_release_follows_adsr2_rate) {
	spu::Spu spu;
	uploadBlock(spu, 0, 0x04, 0x07, 1);
	// ADSR1 sustain level 15, ADSR2 linear release shift 16 (~32 samples per
	// -8 step): a fixed per-sample release would have reached zero long ago.
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 100);
	const u16 envBefore = spu.readReg(0x00C);
	EXPECT_TRUE(envBefore > 0x7000u);
	spu.writeReg(0x18C, 0x0001);
	spu.step(768 * 500);
	const u16 envAfter = spu.readReg(0x00C);
	EXPECT_TRUE(envAfter > 1000u);
	EXPECT_TRUE(envAfter < envBefore);
}

TEST(psx_spu_adsr_decays_to_sustain_level) {
	spu::Spu spu;
	uploadBlock(spu, 0, 0x04, 0x07, 1);
	// Attack fast, decay shift 8, sustain level 8 -> target 9*0x800 = 0x4800;
	// sustain rate shift 31/step 0 effectively holds for this window.
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x0088, 0x1F00, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 1000);
	const u16 env = spu.readReg(0x00C);
	EXPECT_TRUE(env <= 0x4800u);
	EXPECT_TRUE(env >= 0x4400u);
}

TEST(psx_spu_status_and_live_register_readback) {
	spu::Spu spu;
	spu.writeReg(0x1AA, 0xC010);
	EXPECT_EQ(spu.readReg(0x1AE) & 0x3Fu, 0x10u);
	spu.writeReg(0x180, 0x2000); // direct main volume L: 0x2000 << 1 = 0x4000
	EXPECT_EQ(spu.readReg(0x1B8), 0x4000u);
	spu.writeReg(0x00C, 0x1234); // ENVX manual write
	EXPECT_EQ(spu.readReg(0x00C), 0x1234u);
}

TEST(psx_spu_negative_direct_volume_inverts_phase) {
	auto render = [](u16 volume) {
		spu::Spu spu;
		uploadBlock(spu, 0, 0x04, 0x07, 1);
		configureVoice(spu, 0, 0x1000, volume, volume, 0x000F, 0x0010, 0);
		spu.writeReg(0x180, 0x3FFF);
		spu.writeReg(0x182, 0x3FFF);
		spu.writeReg(0x1AA, 0xC000);
		spu.writeReg(0x188, 0x0001);
		spu.step(768 * 64);
		std::vector<s16> samples(64 * 2);
		spu.takeSamples(samples.data(), 64);
		return samples;
	};
	const std::vector<s16> positive = render(0x3FFF);
	const std::vector<s16> negative = render(0x4000);
	size_t index = 0;
	while (index < positive.size() && positive[index] == 0) {
		++index;
	}
	EXPECT_TRUE(index < positive.size());
	EXPECT_TRUE(index < negative.size());
	if (index < positive.size() && index < negative.size()) {
		EXPECT_TRUE(positive[index] > 0);
		EXPECT_TRUE(negative[index] < 0);
	}
}
