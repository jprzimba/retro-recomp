#include "test_framework.h"
#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/io/cdrom_drive.h"
#include "core/psx/hardware/io/cdrom_disk.h"
#include "core/psx/hardware/spu/spu.h"
#include <cstring>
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

	void configureCdInput(spu::Spu &spu, bool enabled = true) {
		spu.writeReg(0x180, 0x3FFF); // main volume L
		spu.writeReg(0x182, 0x3FFF); // main volume R
		spu.writeReg(0x1B0, 0x7FFF); // CD input volume L
		spu.writeReg(0x1B2, 0x7FFF); // CD input volume R
		spu.writeReg(0x1AA, enabled ? 0xC001 : 0xC000); // enable, unmute, I2SA on
	}

	void cdQueueCommand(io::CdromDrive &cdrom, u8 cmd, std::initializer_list<u8> params = {}) {
		cdrom.write_reg(0, 0);
		for (u8 p : params) {
			cdrom.write_reg(2, p);
		}
		cdrom.write_reg(1, cmd);
	}

	std::vector<u8> makeXaSector(u8 file, u8 channel, u8 submode = 0x64, u8 coding = 0x01) {
		std::vector<u8> sector(io::SECTOR_SIZE, 0);
		sector[0] = 0x00;
		for (int i = 1; i <= 10; ++i) {
			sector[static_cast<size_t>(i)] = 0xFF;
		}
		sector[11] = 0x00;
		sector[12] = 0x00;
		sector[13] = 0x02;
		sector[14] = 0x00;
		sector[15] = 0x02; // Mode 2
		sector[16] = file;
		sector[17] = channel;
		sector[18] = submode;
		sector[19] = coding;
		std::memcpy(sector.data() + 20, sector.data() + 16, 4);
		// 18 sound groups of 128 bytes; each group has a 16-byte header and
		// 112 bytes of packed 4-bit ADPCM data.
		for (u32 group = 0; group < 18; ++group) {
			u8 *chunk = sector.data() + 24 + group * 128;
			for (u32 blk = 0; blk < 4; ++blk) {
				chunk[4 + blk * 2] = 0x00; // left / odd block: filter 0, loudest shift
				chunk[4 + blk * 2 + 1] = 0x00; // right / even block
			}
			std::memcpy(chunk + 0, chunk + 4, 4);
			std::memcpy(chunk + 8, chunk + 4, 4);
			std::memcpy(chunk + 12, chunk + 8, 4);
			for (u32 i = 16; i < 128; ++i) {
				chunk[i] = 0x11; // +1 nibble on both channels
			}
		}
		return sector;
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

TEST(psx_spu_cd_audio_input_mixes_and_respects_i2sa_gate) {
	auto render = [](bool enabled) {
		spu::Spu spu;
		configureCdInput(spu, enabled);
		for (int i = 0; i < 64; ++i) {
			spu.pushCdAudioFrame(10000, -10000);
		}
		spu.step(768 * 64);
		std::vector<s16> samples(64 * 2);
		EXPECT_EQ(spu.takeSamples(samples.data(), 64), 64u);
		return samples;
	};
	const std::vector<s16> on = render(true);
	EXPECT_TRUE(on[0] > 9000);
	EXPECT_TRUE(on[1] < -9000);
	const std::vector<s16> off = render(false);
	EXPECT_EQ(peakAbs(off), 0);
}

TEST(psx_cdrom_xa_adpcm_decodes_and_resamples_to_spu_input) {
	cpu::Interrupts interrupts {};
	spu::Spu spu;
	configureCdInput(spu);

	io::CdromDrive cdrom;
	cdrom.init(&interrupts);
	cdrom.setAudioSink(&spu);
	const std::vector<u8> sector = makeXaSector(1, 1);
	cdrom.insert_disk_memory(sector.data(), sector.size());
	cdrom.reset();

	cdQueueCommand(cdrom, 0x0E, { 0x40 }); // Setmode: XA-ADPCM enable, normal speed
	cdrom.write_reg(0, 0);
	cdrom.read_reg(1); // consume ACK response
	cdQueueCommand(cdrom, 0x02, { 0x00, 0x02, 0x00 }); // Setloc ..:02:00 = LBA 150
	cdQueueCommand(cdrom, 0x1B); // ReadS
	for (u32 i = 0; i < 2000; ++i) {
		cdrom.step();
	}

	// One 37800 Hz stereo XA sector (2016 source frames) becomes 2352
	// 44.1 kHz frames: 2016 * 7 / 6.
	spu.step(768 * 2400);
	std::vector<s16> samples(2400 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 2400), 2400u);
	EXPECT_TRUE(peakAbs(samples, 100 * 2, 2200 * 2) > 1000);
	EXPECT_EQ(peakAbs(samples, 2360 * 2, 2400 * 2), 0);
}

TEST(psx_cdrom_xa_filter_skips_nonmatching_sector_without_int1) {
	cpu::Interrupts interrupts {};
	spu::Spu spu;
	configureCdInput(spu);

	io::CdromDrive cdrom;
	cdrom.init(&interrupts);
	cdrom.setAudioSink(&spu);
	const std::vector<u8> sector = makeXaSector(1, 1);
	cdrom.insert_disk_memory(sector.data(), sector.size());
	cdrom.reset();

	cdQueueCommand(cdrom, 0x0D, { 0x02, 0x05 }); // Setfilter file 2, channel 5
	cdQueueCommand(cdrom, 0x0E, { 0x48 }); // Setmode: XA enable + XA filter
	cdQueueCommand(cdrom, 0x02, { 0x00, 0x02, 0x00 });
	cdQueueCommand(cdrom, 0x1B);
	cdrom.write_reg(0, 0);
	while ((cdrom.read_reg(0) & 0x20u) != 0) {
		cdrom.read_reg(1); // drain command ACK response
	}
	for (u32 i = 0; i < 2000; ++i) {
		cdrom.step();
	}
	EXPECT_EQ(cdrom.read_reg(0) & 0x20u, 0u); // no INT1 data response
	spu.step(768 * 128);
	std::vector<s16> samples(128 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 128), 128u);
	EXPECT_EQ(peakAbs(samples), 0);
}

TEST(psx_cdrom_cdda_play_track_decodes_big_endian_stereo) {
	cpu::Interrupts interrupts {};
	spu::Spu spu;
	configureCdInput(spu);

	std::vector<u8> audio(io::SECTOR_SIZE, 0);
	for (size_t frame = 0; frame < io::SECTOR_SIZE / 4; ++frame) {
		audio[frame * 4 + 0] = 0x10; // left +0x1000
		audio[frame * 4 + 1] = 0x00;
		audio[frame * 4 + 2] = 0xF0; // right -0x1000
		audio[frame * 4 + 3] = 0x00;
	}
	io::CdromMemoryTrack track;
	track.type = io::CdromTrack::DataType::Audio;
	track.number = 1;
	track.frame_count = 1;
	track.data_size = audio.size();

	io::CdromDrive cdrom;
	cdrom.init(&interrupts);
	cdrom.setAudioSink(&spu);
	cdrom.insert_disk_memory_tracks(audio.data(), audio.size(), { track });
	cdrom.reset();

	cdQueueCommand(cdrom, 0x03, { 0x01 }); // Play track 1
	for (u32 i = 0; i < 2000; ++i) {
		cdrom.step();
	}
	spu.step(768 * 588);
	std::vector<s16> samples(588 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 588), 588u);
	EXPECT_TRUE(samples[0] > 3000);
	EXPECT_TRUE(samples[1] < -3000);
}

TEST(psx_spu_cd_audio_input_is_silent_when_i2sa_disabled) {
	spu::Spu spu;
	configureCdInput(spu, false);
	for (int i = 0; i < 32; ++i) {
		spu.pushCdAudioFrame(12000, -12000);
	}
	spu.step(768 * 32);
	std::vector<s16> samples(32 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 32), 32u);
	EXPECT_EQ(peakAbs(samples), 0);
}

TEST(psx_spu_start_address_ignores_low_bit_and_wraps_ram) {
	spu::Spu spu;
	// Block at the last 16-byte-aligned slot in SPU RAM (0x7FFF0). The
	// register is in 8-byte units, and hardware ignores bit0 so an odd value
	// must still decode the aligned block instead of reading past RAM.
	uploadBlock(spu, 0x7FFF0, 0x04, 0x07, 1);
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0xFFFF);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 128);
	std::vector<s16> samples(128 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 128), 128u);
	EXPECT_TRUE(peakAbs(samples) > 0);
}

TEST(psx_spu_disable_keys_off_voices_and_ignores_key_on) {
	spu::Spu spu;
	uploadBlock(spu, 0, 0x04, 0x07, 1);
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	spu.step(768 * 32);
	std::vector<s16> samples(32 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 32), 32u);
	EXPECT_TRUE(peakAbs(samples) > 0);

	// SPUCNT bit15=0 is a soft reset/key-off: voices are silenced and forced
	// to ADSR volume 0 immediately.
	spu.writeReg(0x1AA, 0x4000);
	EXPECT_EQ(spu.voiceOnMask(), 0u);
	EXPECT_EQ(spu.readReg(0x00C), 0u);
	// Key On writes are ignored while the SPU is disabled.
	spu.writeReg(0x188, 0x0001);
	EXPECT_EQ(spu.voiceOnMask(), 0u);
	spu.step(768 * 32);
	EXPECT_EQ(spu.takeSamples(samples.data(), 32), 32u);
	EXPECT_EQ(peakAbs(samples), 0);
	// Re-enabling does not resurrect the disabled voice.
	spu.writeReg(0x1AA, 0xC000);
	spu.step(768 * 32);
	EXPECT_EQ(spu.takeSamples(samples.data(), 32), 32u);
	EXPECT_EQ(peakAbs(samples), 0);
}

TEST(psx_spu_pending_queue_trim_keeps_stereo_frames_aligned) {
	spu::Spu spu;
	uploadBlock(spu, 0, 0x04, 0x07, 1);
	// Right channel silent so a half-sample shift is observable.
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x0000, 0x000F, 0x0010, 0);
	spu.writeReg(0x180, 0x3FFF);
	spu.writeReg(0x182, 0x3FFF);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0001);
	constexpr u32 kFrames = spu::Spu::kSampleRate * 4 + 1; // odd frame count past the cap
	spu.step(768u * kFrames);
	spu.step(768u * 16u); // triggers the backlog trim
	std::vector<s16> samples(64 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 64), 64u);
	bool sawLeft = false;
	for (size_t i = 0; i < 64; ++i) {
		if (samples[i * 2] != 0) {
			sawLeft = true;
		}
		EXPECT_EQ(samples[i * 2 + 1], 0);
	}
	EXPECT_TRUE(sawLeft);
}

TEST(psx_spu_volume_sweep_steps_and_handles_negative_phase) {
	spu::Spu spu;
	// Linear sweep, shift 11 (one step per sample), step 0 (+7/sample).
	spu.writeReg(0x180, 0x0000); // direct level 0
	spu.writeReg(0x180, 0x802C); // sweep bit15 + shift 11 + step 0
	spu.step(768 * 10);
	const u16 linear = spu.readReg(0x1B8);
	EXPECT_TRUE(linear >= 60u && linear <= 80u);

	// Negative-phase linear sweep starting from a positive level decreases
	// gradually toward zero instead of jumping across the sign immediately.
	spu.writeReg(0x180, 0x2000); // direct level 0x4000
	spu.writeReg(0x180, 0x902C); // sweep bit15 + negative phase + shift 11
	spu.step(768);
	const u16 stepped = spu.readReg(0x1B8);
	EXPECT_TRUE(stepped > 0x3000u && stepped <= 0x4000u);
}

TEST(psx_spu_mix_saturates_voices_before_main_volume) {
	spu::Spu spu;
	// Filter 0, shift 0, +7 nibbles -> loud constant ADPCM block on two voices.
	uploadBlock(spu, 0, 0x00, 0x07, 7);
	configureVoice(spu, 0, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0);
	configureVoice(spu, 1, 0x1000, 0x3FFF, 0x3FFF, 0x000F, 0x0010, 0);
	// Main volume 0x2000 = half. The two voices overflow 16 bits before main
	// volume; hardware clamps the voice sum to 0x7FFF first (about 16383 out).
	spu.writeReg(0x180, 0x2000);
	spu.writeReg(0x182, 0x2000);
	spu.writeReg(0x1AA, 0xC000);
	spu.writeReg(0x188, 0x0003);
	spu.step(768 * 64);
	std::vector<s16> samples(64 * 2);
	EXPECT_EQ(spu.takeSamples(samples.data(), 64), 64u);
	const int tailPeak = peakAbs(samples, 16 * 2, 64 * 2);
	EXPECT_TRUE(tailPeak > 8000);
	EXPECT_TRUE(tailPeak <= 16400);
}
