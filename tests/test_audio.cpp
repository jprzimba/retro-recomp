#include "test_framework.h"
#include "hardware/audio/ym2612.h"
#include "hardware/audio/psg.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace {

int peakOf(const std::vector<md::s16>& samples) {
    int peak = 0;
    for (md::s16 v : samples) peak = std::max(peak, std::abs(static_cast<int>(v)));
    return peak;
}

// Configure one channel (0-5) with all four operators audible and key it on.
void setupYmChannel(md::Ym2612& ym, int channel, md::u16 fnum, md::u8 block, bool bank1,
                    md::u8 tl) {
    const md::u32 portAddr = bank1 ? 2 : 0;
    const md::u32 portData = bank1 ? 3 : 1;
    const md::u32 chInBank = channel % 3;
    for (md::u32 op = 0; op < 4; ++op) {
        // Register order is S1, S3, S2, S4: offsets 0, 8, 4, 12.
        const md::u8 off = static_cast<md::u8>(((op & 1u) << 3) | ((op >> 1) << 2));
        auto wr = [&](md::u8 reg, md::u8 val) {
            ym.write(portAddr, reg);
            ym.write(portData, val);
        };
        wr(static_cast<md::u8>(0x30 + off), 0x01); // MUL = 1
        wr(static_cast<md::u8>(0x40 + off), tl);   // TL
        wr(static_cast<md::u8>(0x50 + off), 0x1F); // AR = fast
        wr(static_cast<md::u8>(0x60 + off), 0x00); // DR
        wr(static_cast<md::u8>(0x70 + off), 0x00); // SR
        wr(static_cast<md::u8>(0x80 + off), 0x00); // SL = 0, RR = 0
    }
    auto wrGlobal = [&](md::u8 reg, md::u8 val) {
        ym.write(portAddr, reg);
        ym.write(portData, val);
    };
    const md::u8 lowReg = static_cast<md::u8>(0xA0 + chInBank);
    const md::u8 highReg = static_cast<md::u8>(0xA4 + chInBank);
    const md::u8 algReg = static_cast<md::u8>(0xB0 + chInBank);
    const md::u8 panReg = static_cast<md::u8>(0xB4 + chInBank);
    wrGlobal(lowReg, static_cast<md::u8>(fnum & 0xFF));
    wrGlobal(highReg, static_cast<md::u8>(((fnum >> 8) & 0x07) | ((block & 0x07) << 3)));
    wrGlobal(algReg, 0x07); // algorithm 7, no feedback
    wrGlobal(panReg, 0xC0); // both speakers, no LFO
    // Key-on channel field: 0,1,2 for channels 1-3 and 4,5,6 for channels 4-6.
    const md::u8 keyCode = static_cast<md::u8>(channel < 3 ? channel : channel + 1);
    ym.write(0, 0x28);
    ym.write(1, static_cast<md::u8>(0xF0 | keyCode));
}

} // namespace

TEST(ym2612_percussive_envelope_decays_at_rate) {
    md::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // Percussive patch: sustain level 15 (decay to silence) and decay rate 8.
    // The envelope must take thousands of samples, not ~127 (a 3 ms click).
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x00);
    ym.write(0, 0x60);
    ym.write(1, 0x08); // OP1 DR = 8
    ym.write(0, 0x64);
    ym.write(1, 0x08); // OP3 DR = 8
    ym.write(0, 0x68);
    ym.write(1, 0x08); // OP2 DR = 8
    ym.write(0, 0x6C);
    ym.write(1, 0x08); // OP4 DR = 8
    ym.write(0, 0x80);
    ym.write(1, 0xF0); // OP1 SL = 15, RR = 0
    ym.write(0, 0x84);
    ym.write(1, 0xF0); // OP3 SL = 15
    ym.write(0, 0x88);
    ym.write(1, 0xF0); // OP2 SL = 15
    ym.write(0, 0x8C);
    ym.write(1, 0xF0); // OP4 SL = 15
    ym.write(0, 0x28);
    ym.write(1, 0xF0); // key on channel 1, all operators
    ym.write(0, 0x28);
    ym.write(1, 0xF0);

    std::vector<md::s16> early(1024 * 2);
    ym.generate(early.data(), 1024);
    // Skip past the attack (~127 samples) and measure the decay tail.
    std::vector<md::s16> tail(2048 * 2);
    ym.generate(tail.data(), 2048);
    EXPECT_TRUE(peakOf(tail) > 0);
}

TEST(ym2612_keyon_channel_encoding) {
    md::Ym2612 ym;
    ym.init();
    // The $28 channel field is 0,1,2 for channels 1-3 and 4,5,6 for channels
    // 4-6; 3 and 7 are not channel selectors. A linear decode shifts every
    // upper channel and drops channel 6, which silences real parts.
    const md::u8 codes[6] = {0, 1, 2, 4, 5, 6};
    for (int ch = 0; ch < 6; ++ch) {
        ym.write(0, 0x28);
        ym.write(1, static_cast<md::u8>(0xF0 | codes[ch]));
    }
    for (int ch = 0; ch < 6; ++ch) EXPECT_EQ(ym.keyOnChannel(ch), 1ull);
    // Code 3 is not a channel and must not key anything.
    ym.write(0, 0x28);
    ym.write(1, 0xF3);
    for (int ch = 0; ch < 6; ++ch) EXPECT_EQ(ym.keyOnChannel(ch), 1ull);
    // Operator bits: only the selected operator is started.
    ym.write(0, 0x28);
    ym.write(1, 0x84); // channel 4 (code 4), S3 only
    EXPECT_EQ(ym.keyOnChannel(3), 2ull);
}

TEST(ym2612_bank0_operator_registers_produce_audio) {
    md::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // Bank 1 (channels 4-6) is silent so only channel 1 can sound.
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x00);
    setupYmChannel(ym, 3, 0x21D, 4, true, 0x7F);

    std::vector<md::s16> out(512 * 2);
    ym.generate(out.data(), 512);
    EXPECT_TRUE(peakOf(out) > 0);
}

TEST(ym2612_bank1_operator_registers_produce_audio) {
    md::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // Bank 0 (channels 1-3) is silent so only channel 4 can sound. If the
    // banked operator registers were read from the wrong bank this would be
    // silent (bank 0 TL = 0x7F).
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x7F);
    setupYmChannel(ym, 3, 0x21D, 4, true, 0x00);

    std::vector<md::s16> out(512 * 2);
    ym.generate(out.data(), 512);
    EXPECT_TRUE(peakOf(out) > 0);
}

TEST(ym2612_tone_frequency_is_correct_at_48k) {
    md::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // fnum 0x21D, block 4 => ~440 Hz on the YM2612 clock (7.67 MHz).
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x00);

    std::vector<md::s16> out(48000 * 2);
    ym.generate(out.data(), 48000);
    int crossings = 0;
    for (int i = 24000; i < 48000; ++i) {
        const md::s16 a = out[(i - 1) * 2];
        const md::s16 b = out[i * 2];
        if ((a < 0 && b >= 0) || (a >= 0 && b < 0)) ++crossings;
    }
    // Half a second of a 440 Hz tone has ~440 zero crossings (220 cycles).
    EXPECT_TRUE(crossings >= 380 && crossings <= 520);
}

TEST(ym2612_and_psg_volume_groups) {
    md::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x00); // music group (channel 1)
    setupYmChannel(ym, 4, 0x21D, 4, true, 0x00);  // effects group (channel 5)

    std::vector<md::s16> out(1024 * 2);
    ym.setVolumes(0, 0);
    ym.generate(out.data(), 1024);
    EXPECT_TRUE(peakOf(out) == 0);
    ym.setVolumes(100, 100);
    ym.generate(out.data(), 1024);
    EXPECT_TRUE(peakOf(out) > 0);

    md::Psg psg;
    psg.init();
    psg.setSampleRate(48000);
    psg.write(0x90);
    psg.write(0x08);
    psg.write(0x8F);
    psg.write(0x00);
    psg.setVolume(0);
    psg.generate(out.data(), 1024);
    EXPECT_TRUE(peakOf(out) == 0);
    psg.setVolume(100);
    psg.generate(out.data(), 1024);
    EXPECT_TRUE(peakOf(out) > 0);
}

TEST(psg_tone_period_and_volume_produce_audio) {
    md::Psg psg;
    psg.init();
    psg.setSampleRate(48000);
    // Channel 0 frequency low nibble, then high 6 bits (period 0x80).
    psg.write(0x90);
    psg.write(0x08);
    // Latched volume = 15 (silent), then data 0 -> full volume.
    psg.write(0x8F);
    psg.write(0x00);

    std::vector<md::s16> out(512 * 2);
    psg.generate(out.data(), 512);
    EXPECT_TRUE(peakOf(out) > 0);

    int transitions = 0;
    for (size_t i = 1; i < 512; ++i) {
        if (out[i * 2] != out[(i - 1) * 2]) ++transitions;
    }
    EXPECT_TRUE(transitions > 4);
}
