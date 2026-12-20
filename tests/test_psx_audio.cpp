#include "test_framework.h"
#include "core/psx/hardware/spu/spu.h"
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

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
    spu.writeReg(0x1AA, 0x8000); // SPU enable
    spu.writeReg(0x188, 0x0001); // key on voice 0

    // 200 output samples = 153600 system cycles.
    spu.step(768 * 200);
    std::vector<s16> samples(200 * 2);
    const u32 got = spu.takeSamples(samples.data(), 200);
    EXPECT_EQ(got, 200u);
    int peak = 0;
    for (s16 s : samples) {
        if (s > peak) peak = s;
        if (-s > peak) peak = -s;
    }
    EXPECT_TRUE(peak > 0);
}

TEST(psx_spu_is_silent_before_key_on) {
    spu::Spu spu;
    spu.writeReg(0x1AA, 0x8000);
    spu.step(768 * 32);
    std::vector<s16> samples(32 * 2);
    const u32 got = spu.takeSamples(samples.data(), 32);
    EXPECT_EQ(got, 32u);
    for (s16 s : samples) {
        EXPECT_EQ(static_cast<int>(s), 0);
    }
}
