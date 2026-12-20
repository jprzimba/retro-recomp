#include "test_framework.h"
#include "core/megadrive/hardware/audio/ym2612.h"
#include "core/megadrive/hardware/audio/psg.h"
#include "core/megadrive/runtime/machine.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace {

int peakOf(const std::vector<RetroRecomp::s16>& samples) {
    int peak = 0;
    for (RetroRecomp::s16 v : samples) peak = std::max(peak, std::abs(static_cast<int>(v)));
    return peak;
}

// Configure one channel (0-5) with all four operators audible and key it on.
void setupYmChannel(RetroRecomp::Ym2612& ym, int channel, RetroRecomp::u16 fnum, RetroRecomp::u8 block, bool bank1,
                    RetroRecomp::u8 tl) {
    const RetroRecomp::u32 portAddr = bank1 ? 2 : 0;
    const RetroRecomp::u32 portData = bank1 ? 3 : 1;
    const RetroRecomp::u32 chInBank = channel % 3;
    for (RetroRecomp::u32 op = 0; op < 4; ++op) {
        // Register order is S1, S3, S2, S4: offsets 0, 8, 4, 12.
        const RetroRecomp::u8 off = static_cast<RetroRecomp::u8>(((op & 1u) << 3) | ((op >> 1) << 2));
        auto wr = [&](RetroRecomp::u8 reg, RetroRecomp::u8 val) {
            ym.write(portAddr, reg);
            ym.write(portData, val);
        };
        wr(static_cast<RetroRecomp::u8>(0x30 + off), 0x01); // MUL = 1
        wr(static_cast<RetroRecomp::u8>(0x40 + off), tl);   // TL
        wr(static_cast<RetroRecomp::u8>(0x50 + off), 0x1F); // AR = fast
        wr(static_cast<RetroRecomp::u8>(0x60 + off), 0x00); // DR
        wr(static_cast<RetroRecomp::u8>(0x70 + off), 0x00); // SR
        wr(static_cast<RetroRecomp::u8>(0x80 + off), 0x00); // SL = 0, RR = 0
    }
    auto wrGlobal = [&](RetroRecomp::u8 reg, RetroRecomp::u8 val) {
        ym.write(portAddr, reg);
        ym.write(portData, val);
    };
    const RetroRecomp::u8 lowReg = static_cast<RetroRecomp::u8>(0xA0 + chInBank);
    const RetroRecomp::u8 highReg = static_cast<RetroRecomp::u8>(0xA4 + chInBank);
    const RetroRecomp::u8 algReg = static_cast<RetroRecomp::u8>(0xB0 + chInBank);
    const RetroRecomp::u8 panReg = static_cast<RetroRecomp::u8>(0xB4 + chInBank);
    wrGlobal(lowReg, static_cast<RetroRecomp::u8>(fnum & 0xFF));
    wrGlobal(highReg, static_cast<RetroRecomp::u8>(((fnum >> 8) & 0x07) | ((block & 0x07) << 3)));
    wrGlobal(algReg, 0x07); // algorithm 7, no feedback
    wrGlobal(panReg, 0xC0); // both speakers, no LFO
    // Key-on channel field: 0,1,2 for channels 1-3 and 4,5,6 for channels 4-6.
    const RetroRecomp::u8 keyCode = static_cast<RetroRecomp::u8>(channel < 3 ? channel : channel + 1);
    ym.write(0, 0x28);
    ym.write(1, static_cast<RetroRecomp::u8>(0xF0 | keyCode));
}

} // namespace

TEST(ym2612_percussive_envelope_decays_at_rate) {
    RetroRecomp::Ym2612 ym;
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

    std::vector<RetroRecomp::s16> early(1024 * 2);
    ym.generate(early.data(), 1024);
    // Skip past the attack (~127 samples) and measure the decay tail.
    std::vector<RetroRecomp::s16> tail(2048 * 2);
    ym.generate(tail.data(), 2048);
    EXPECT_TRUE(peakOf(tail) > 0);
}

TEST(ym2612_keyon_channel_encoding) {
    RetroRecomp::Ym2612 ym;
    ym.init();
    // The $28 channel field is 0,1,2 for channels 1-3 and 4,5,6 for channels
    // 4-6; 3 and 7 are not channel selectors. A linear decode shifts every
    // upper channel and drops channel 6, which silences real parts.
    const RetroRecomp::u8 codes[6] = {0, 1, 2, 4, 5, 6};
    for (int ch = 0; ch < 6; ++ch) {
        ym.write(0, 0x28);
        ym.write(1, static_cast<RetroRecomp::u8>(0xF0 | codes[ch]));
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
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // Bank 1 (channels 4-6) is silent so only channel 1 can sound.
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x00);
    setupYmChannel(ym, 3, 0x21D, 4, true, 0x7F);

    std::vector<RetroRecomp::s16> out(512 * 2);
    ym.generate(out.data(), 512);
    EXPECT_TRUE(peakOf(out) > 0);
}

TEST(ym2612_bank1_operator_registers_produce_audio) {
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // Bank 0 (channels 1-3) is silent so only channel 4 can sound. If the
    // banked operator registers were read from the wrong bank this would be
    // silent (bank 0 TL = 0x7F).
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x7F);
    setupYmChannel(ym, 3, 0x21D, 4, true, 0x00);

    std::vector<RetroRecomp::s16> out(512 * 2);
    ym.generate(out.data(), 512);
    EXPECT_TRUE(peakOf(out) > 0);
}

TEST(ym2612_algorithm4_topology) {
    // Algorithm 4 is (O1->O2)+(O3->O4) with carriers O2 and O4. Reference:
    // ymfm s_algorithm_ops (ALGORITHM(1,0,3, 0,1,0)) and Genesis Plus GX
    // setup_connection case 4. O1 and O3 are modulators only. The previous
    // table both routed O3 into O4 and summed O3 as a carrier, inflating
    // algorithm-4 voices with a spurious third carrier.
    auto renderAlg4 = [](RetroRecomp::u8 loudOffset) {
        RetroRecomp::Ym2612 ym;
        ym.init();
        ym.setSampleRate(48000);
        setupYmChannel(ym, 0, 0x21D, 4, false, 0x7F); // start silent
        auto wr = [&](RetroRecomp::u8 reg, RetroRecomp::u8 val) {
            ym.write(0, reg);
            ym.write(1, val);
        };
        // Register blocks: O1=0x00, O3=0x04, O2=0x08, O4=0x0C.
        const RetroRecomp::u8 offsets[4] = {0x00, 0x04, 0x08, 0x0C};
        for (RetroRecomp::u8 off : offsets) {
            wr(static_cast<RetroRecomp::u8>(0x40 + off),
               static_cast<RetroRecomp::u8>(off == loudOffset ? 0x00 : 0x7F));
            wr(static_cast<RetroRecomp::u8>(0x50 + off), 0x1F); // fast attack
            wr(static_cast<RetroRecomp::u8>(0x60 + off), 0x00); // no decay
            wr(static_cast<RetroRecomp::u8>(0x70 + off), 0x00);
            wr(static_cast<RetroRecomp::u8>(0x80 + off), 0x00); // SL = 0
        }
        wr(0xB0, 0x04); // algorithm 4
        wr(0x28, 0xF0); // key on all operators
        std::vector<RetroRecomp::s16> out(2048 * 2);
        ym.generate(out.data(), 2048);
        return peakOf(out);
    };
    EXPECT_TRUE(renderAlg4(0x08) > 4000);  // O2 is a carrier
    EXPECT_TRUE(renderAlg4(0x0C) > 4000);  // O4 is a carrier
    EXPECT_TRUE(renderAlg4(0x04) <= 8);    // O3 modulates O4 only
    EXPECT_TRUE(renderAlg4(0x00) <= 8);    // O1 modulates O2 only
}

TEST(ym2612_algorithm6_operator1_only_modulates_operator2) {
    // Algorithm 6 is (O1->O2)+O3+O4 with carriers O2, O3 and O4. O1 must not
    // reach O3 (the previous table routed O1 to both O2 and O3). With O2 and
    // O4 silenced, changing O1's level must not alter the O3 carrier at all.
    auto render = [](RetroRecomp::u8 o1tl) {
        RetroRecomp::Ym2612 ym;
        ym.init();
        ym.setSampleRate(48000);
        setupYmChannel(ym, 0, 0x21D, 4, false, 0x7F); // all silent
        auto wr = [&](RetroRecomp::u8 reg, RetroRecomp::u8 val) {
            ym.write(0, reg);
            ym.write(1, val);
        };
        wr(0x40 + 0x00, o1tl); // O1 level (modulator)
        wr(0x40 + 0x04, 0x00); // O3 (register block 0x04) is the carrier
        wr(0x40 + 0x08, 0x7F); // O2 silent
        wr(0x40 + 0x0C, 0x7F); // O4 silent
        for (RetroRecomp::u8 off : {RetroRecomp::u8(0x00), RetroRecomp::u8(0x04), RetroRecomp::u8(0x08), RetroRecomp::u8(0x0C)}) {
            wr(static_cast<RetroRecomp::u8>(0x50 + off), 0x1F);
            wr(static_cast<RetroRecomp::u8>(0x60 + off), 0x00);
            wr(static_cast<RetroRecomp::u8>(0x70 + off), 0x00);
            wr(static_cast<RetroRecomp::u8>(0x80 + off), 0x00);
        }
        wr(0xB0, 0x06); // algorithm 6
        wr(0x28, 0xF0);
        std::vector<RetroRecomp::s16> out(1024 * 2);
        ym.generate(out.data(), 1024);
        return out;
    };
    const std::vector<RetroRecomp::s16> loud = render(0x00);
    const std::vector<RetroRecomp::s16> silent = render(0x7F);
    EXPECT_TRUE(peakOf(loud) > 4000);
    // Silent operators leave a +/-1 truncation residue, so compare with a small
    // tolerance while still rejecting the old O1->O3 modulation path.
    int maxDiff = 0;
    for (size_t i = 0; i < loud.size(); ++i) {
        maxDiff = std::max(maxDiff, std::abs(static_cast<int>(loud[i]) -
                                             static_cast<int>(silent[i])));
    }
    EXPECT_TRUE(maxDiff <= 8);
}

TEST(ym2612_slow_decay_keeps_note_body_loud) {
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x7F); // all silent
    auto wr = [&](RetroRecomp::u8 reg, RetroRecomp::u8 val) {
        ym.write(0, reg);
        ym.write(1, val);
    };
    // Only O4 sounds: TL = 0, AR = 31 (instant attack), DR = 4 (slow), SL = 11
    // (-33 dB), SR = 8. On hardware the decay to the sustain level takes over a
    // second, so the note body stays near full level for a long time. The old
    // linear rate model reached SL within a handful of samples, which is the
    // ~13 dB bass deficit measured against Kega Fusion.
    wr(0x30 + 0x0C, 0x01); // O4 MUL = 1
    wr(0x40 + 0x0C, 0x00); // TL = 0
    wr(0x50 + 0x0C, 0x1F); // AR = 31
    wr(0x60 + 0x0C, 0x04); // DR = 4
    wr(0x70 + 0x0C, 0x08); // SR = 8
    wr(0x80 + 0x0C, 0xB6); // SL = 11, RR = 6
    wr(0xB0, 0x07);        // algorithm 7
    wr(0x28, 0xF0);        // key on all operators
    std::vector<RetroRecomp::s16> out(2048 * 2);
    ym.generate(out.data(), 2048);
    // A full-scale operator is ~8191; after 2048 output samples the slow decay
    // has advanced only ~1 dB, so the peak must remain a large fraction of it.
    EXPECT_TRUE(peakOf(out) > 4000);
}

TEST(ym2612_tone_frequency_is_correct_at_48k) {
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // fnum 0x21D, block 4 => ~220 Hz on the YM2612 clock (7.67 MHz). This is the
    // canonical datasheet relation fnote = fnum*M/(144*2^(21-block)); the old
    // 2^(20-block) denominator doubled every frequency (here 440 Hz), one octave
    // above the hardware.
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x00);

    std::vector<RetroRecomp::s16> out(48000 * 2);
    ym.generate(out.data(), 48000);
    int crossings = 0;
    for (int i = 24000; i < 48000; ++i) {
        const RetroRecomp::s16 a = out[(i - 1) * 2];
        const RetroRecomp::s16 b = out[i * 2];
        if ((a < 0 && b >= 0) || (a >= 0 && b < 0)) ++crossings;
    }
    // Half a second of a 220 Hz tone has ~220 zero crossings (110 cycles).
    EXPECT_TRUE(crossings >= 185 && crossings <= 255);
}

TEST(ym2612_a4_frequency_matches_hardware) {
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    // A4 = 440 Hz on the YM2612 is fnum 0x43B, block 4:
    // 1083 * 7670453 / (144 * 2^17) = 440.1 Hz. This anchors the absolute tuning
    // to the datasheet instead of to the phase-increment implementation.
    setupYmChannel(ym, 0, 0x43B, 4, false, 0x00);

    std::vector<RetroRecomp::s16> out(48000 * 2);
    ym.generate(out.data(), 48000);
    int crossings = 0;
    for (int i = 24000; i < 48000; ++i) {
        const RetroRecomp::s16 a = out[(i - 1) * 2];
        const RetroRecomp::s16 b = out[i * 2];
        if ((a < 0 && b >= 0) || (a >= 0 && b < 0)) ++crossings;
    }
    // Half a second of a 440 Hz tone has ~440 zero crossings (220 cycles).
    EXPECT_TRUE(crossings >= 380 && crossings <= 520);
}

TEST(ym2612_dt1_detune_changes_pitch) {
    // DT1 is the real per-operator detune (bits 6-4 of $30-$3F). The chip adds
    // a keycode-dependent offset to the phase increment before the multiplier,
    // so a positive sign must raise the pitch and a negative sign must lower it.
    // A render that ignores DT1 returns identical crossing counts for all three
    // cases. Block 7 / fnum 100 selects keycode 28, where FD 3 gives the
    // maximum 22 detune units (~1.1 Hz).
    auto crossingCount = [](RetroRecomp::u8 dt1reg) {
        RetroRecomp::Ym2612 ym;
        ym.init();
        ym.setSampleRate(48000);
        setupYmChannel(ym, 0, 100, 7, false, 0x20);
        for (RetroRecomp::u32 op = 0; op < 4; ++op) {
            const RetroRecomp::u8 off = static_cast<RetroRecomp::u8>(((op & 1u) << 3) | ((op >> 1) << 2));
            ym.write(0, static_cast<RetroRecomp::u8>(0x30 + off));
            ym.write(1, dt1reg); // MUL = 1 plus the DT1 depth/sign
        }
        std::vector<RetroRecomp::s16> out(48000 * 4 * 2);
        ym.generate(out.data(), 48000 * 4);
        int crossings = 0;
        for (int i = 12000; i < 48000 * 4; ++i) {
            const RetroRecomp::s16 a = out[(i - 1) * 2];
            const RetroRecomp::s16 b = out[i * 2];
            if ((a < 0 && b >= 0) || (a >= 0 && b < 0)) ++crossings;
        }
        return crossings;
    };
    const int flat = crossingCount(0x01);     // DT1 = 0
    const int sharp = crossingCount(0x31);    // FD 3, positive detune
    const int flatter = crossingCount(0x71);  // FD 3, negative detune
    EXPECT_TRUE(sharp > flat + 2);
    EXPECT_TRUE(flatter < flat - 2);
}

TEST(ym2612_and_psg_volume_groups) {
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    setupYmChannel(ym, 0, 0x21D, 4, false, 0x00); // music group (channel 1)
    setupYmChannel(ym, 4, 0x21D, 4, true, 0x00);  // effects group (channel 5)

    std::vector<RetroRecomp::s16> out(1024 * 2);
    ym.setVolumes(0, 0);
    ym.generate(out.data(), 1024);
    EXPECT_TRUE(peakOf(out) == 0);
    ym.setVolumes(100, 100);
    ym.generate(out.data(), 1024);
    EXPECT_TRUE(peakOf(out) > 0);

    RetroRecomp::Psg psg;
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
    RetroRecomp::Psg psg;
    psg.init();
    psg.setSampleRate(48000);
    // SN76489 latch byte: 1 R2 R1 R0 D3..D0. Register 000 (bit4=0) is
    // tone 0 frequency; 001 (bit4=1) is tone 0 volume.
    // Frequency low nibble 0, then data byte high 6 bits (period 0x80).
    psg.write(0x80);
    psg.write(0x08);
    // Latched volume = 15 (silent), then data 0 -> full volume.
    psg.write(0x9F);
    psg.write(0x00);

    std::vector<RetroRecomp::s16> out(512 * 2);
    psg.generate(out.data(), 512);
    EXPECT_TRUE(peakOf(out) > 0);

    int transitions = 0;
    for (size_t i = 1; i < 512; ++i) {
        if (out[i * 2] != out[(i - 1) * 2]) ++transitions;
    }
    EXPECT_TRUE(transitions > 4);
}

TEST(psg_period_zero_is_lowest_tone_1024) {
    // The SN76489 tone counter is 10-bit: period 0 wraps like 1024 and
    // produces the lowest tone (~109 Hz on the 3.579545 MHz clock), not
    // the highest. Clamping period < 2 to 2 turned After Burner II's PSG
    // period-0 write into a constant 22 kHz near-Nyquist buzz. 48,000
    // samples is one second, so the ~109 Hz square has ~218 transitions.
    RetroRecomp::Psg psg;
    psg.init();
    psg.setSampleRate(48000);
    psg.write(0x80); // tone 0 frequency latch, low nibble 0
    psg.write(0x00); // high nibble 0 -> period 0
    psg.write(0x90); // tone 0 volume = 0 (max)
    std::vector<RetroRecomp::s16> out(48000 * 2);
    psg.generate(out.data(), 48000);
    EXPECT_TRUE(peakOf(out) > 0);
    int transitions = 0;
    for (size_t i = 1; i < 48000; ++i) {
        if (out[i * 2] != out[(i - 1) * 2]) ++transitions;
    }
    EXPECT_TRUE(transitions > 190 && transitions < 250);
}

TEST(psg_volume15_latch_is_silent_not_period) {
    // Regression: the SMPS PSG init/silence writes 9F/BF/DF/FF are
    // VOLUME=15 latches (register addresses 001/011/101/111), not
    // frequency writes. Decoding bit 4 inverted turned them into
    // period=15 writes and a later tone-3 frequency write (C0) into
    // volume=0, producing a constant 7457 Hz tone under Sonic 2's
    // title music.
    RetroRecomp::Psg psg;
    psg.init();
    psg.setSampleRate(48000);
    psg.write(0x9F); // tone 0 volume 15
    psg.write(0xBF); // tone 1 volume 15
    psg.write(0xDF); // tone 2 volume 15
    psg.write(0xFF); // noise volume 15
    // Tone 2 frequency = 0 (latch C0 + data 00): still silent at vol 15.
    psg.write(0xC0);
    psg.write(0x00);
    std::vector<RetroRecomp::s16> out(512 * 2);
    psg.generate(out.data(), 512);
    EXPECT_EQ(peakOf(out), 0);
}

TEST(ym2612_timer_a_runs_at_chip_sample_rate) {
    // Timer A must count chip samples (clock/144 = 53.27 kHz), not output
    // samples. TA = 0 gives a reload of 1024 chip samples (~19.2 ms), so the
    // status flag must stay clear for 600 output samples (~13.6 ms) and appear
    // after 1000 (~22.7 ms).
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(44100);
    ym.write(0, 0x24); ym.write(1, 0x00); // TA high = 0
    ym.write(0, 0x25); ym.write(1, 0x00); // TA low  = 0 -> reload 1024
    ym.write(0, 0x27); ym.write(1, 0x05); // load A + enable A flag

    std::vector<RetroRecomp::s16> out(1000 * 2);
    ym.generate(out.data(), 600);
    EXPECT_TRUE((ym.read(0) & 0x01) == 0);
    ym.generate(out.data(), 400);
    EXPECT_TRUE((ym.read(0) & 0x01) != 0);
    // Resetting the flag (bit 4) clears it.
    ym.write(0, 0x27); ym.write(1, 0x15);
    EXPECT_TRUE((ym.read(0) & 0x01) == 0);
}

TEST(ym2612_status_read_keeps_timer_flag_until_reset_bit) {
    // Reading the status port must not acknowledge/clear the timer overflow
    // flag: on hardware the flag latches until the matching reset bit in $27
    // is written, and that reset bit self-clears while the timer keeps
    // running. Ambition of Caesar's sound driver relies on this: it polls
    // status bit 1 after briefly stopping/restarting timer B.
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(44100);
    ym.write(0, 0x26); ym.write(1, 0xFF); // timer B reload = 16 chip samples
    ym.write(0, 0x27); ym.write(1, 0x0A); // load B + enable B flag
    std::vector<RetroRecomp::s16> out(64 * 2);
    ym.generate(out.data(), 64);
    EXPECT_TRUE((ym.read(0) & 0x02) != 0);
    EXPECT_TRUE((ym.read(0) & 0x02) != 0); // second read still latched
    ym.write(0, 0x27); ym.write(1, 0x2A);  // reset B, keep load + enable
    EXPECT_TRUE((ym.read(0) & 0x02) == 0);
    ym.generate(out.data(), 64);           // timer must still be running
    EXPECT_TRUE((ym.read(0) & 0x02) != 0);
}

TEST(ym2612_timer_flag_requires_irq_enable) {
    // The overflow flag is only latched when the matching IRQ-enable bit is set;
    // the counter still runs, so enabling it later latches on the next overflow.
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(44100);
    ym.write(0, 0x24); ym.write(1, 0xFF);
    ym.write(0, 0x25); ym.write(1, 0x03); // TA = 1023 -> reload 1 chip sample
    ym.write(0, 0x27); ym.write(1, 0x01); // load A, IRQ disabled
    std::vector<RetroRecomp::s16> out(64 * 2);
    ym.generate(out.data(), 64);
    EXPECT_TRUE((ym.read(0) & 0x01) == 0);
    // Keep the load bit set and additionally enable the flag: no reload occurs
    // on this write, but reload 1 overflows on the next chip sample.
    ym.write(0, 0x27); ym.write(1, 0x05);
    ym.generate(out.data(), 8);
    EXPECT_TRUE((ym.read(0) & 0x01) != 0);
}

TEST(ym2612_feedback_uses_hardware_shift) {
    // Op1 feedback adds (prev0 + prev1) >> (10 - FB) sine-table steps to the
    // phase. These are 1/1024 cycle each, i.e. 16384 phase units in the 24-bit
    // accumulator. A too-weak scale produces a nearly feedback-free, duller
    // carrier. This checks that FB = 7 measurably changes the carrier waveform
    // while FB = 0 leaves the pure sine intact.
    auto render = [](RetroRecomp::u8 fb, std::vector<RetroRecomp::s16>& out) {
        RetroRecomp::Ym2612 ym;
        ym.init();
        ym.setSampleRate(44100);
        setupYmChannel(ym, 0, 0x21D, 4, false, 0x00);
        // Algorithm 7, feedback in bits 5-3.
        ym.write(0, 0xB0);
        ym.write(1, static_cast<RetroRecomp::u8>(0x07 | (fb << 3)));
        ym.generate(out.data(), 2048);
    };
    std::vector<RetroRecomp::s16> clean(2048 * 2), fed(2048 * 2), mild(2048 * 2);
    render(0, clean);
    render(7, fed);
    render(1, mild);
    double dc = 0.0, df = 0.0, dm = 0.0;
    for (int i = 256; i < 2048; ++i) {
        dc += std::abs(fed[i * 2] - clean[i * 2]);
        dm += std::abs(mild[i * 2] - clean[i * 2]);
        df += std::abs(clean[i * 2]);
    }
    EXPECT_TRUE(df > 0.0);
    // With the hardware shift, FB = 7 modulates ~14x more than FB = 1. A
    // 64x-weaker feedback scale (the old `fb * 2^(FB-1)` model) would make the
    // FB = 7 case as mild as FB = 1 is now, so the ratio, not just an absolute
    // threshold, is what separates the correct scale from a wrong one.
    EXPECT_TRUE(dm / df < 0.05);
    EXPECT_TRUE(dc / df > 0.15);
    EXPECT_TRUE(dc > 8.0 * dm);
}
TEST(audio_bass_boost_lifts_low_frequencies) {
    // The Bass Boost option is an RBJ low-shelf biquad. Measure the gain it
    // applies to a 60 Hz tone (inside the shelf) and a 4 kHz tone (outside):
    // the low band must be lifted by roughly the programmed 12 dB while the
    // high band stays essentially untouched.
    auto measureGain = [](double hz) {
        RetroRecomp::AudioBiquad filter;
        filter.setLowShelf(44100.0, 160.0, 12.0, 0.707);
        RetroRecomp::AudioBiquad reference; // unity (default coefficients)
        double inSq = 0.0, outSq = 0.0, refSq = 0.0;
        const int n = 44100;
        for (int i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / 44100.0;
            const double x = 6000.0 * std::sin(2.0 * 3.14159265358979323846 * hz * t);
            const RetroRecomp::s16 in = static_cast<RetroRecomp::s16>(x);
            const RetroRecomp::s16 out = filter.process(in);
            const RetroRecomp::s16 ref = reference.process(in);
            if (i > 4410) { // skip the transient
                inSq += static_cast<double>(in) * in;
                outSq += static_cast<double>(out) * out;
                refSq += static_cast<double>(ref) * ref;
            }
        }
        (void)inSq;
        return std::sqrt(outSq / refSq);
    };
    const double lowGain = measureGain(60.0);
    const double highGain = measureGain(4000.0);
    EXPECT_TRUE(lowGain > 3.4);   // ~12 dB
    EXPECT_TRUE(lowGain < 4.4);
    EXPECT_TRUE(highGain > 0.9);
    EXPECT_TRUE(highGain < 1.1);
}

TEST(ym2612_high_quality_reduces_aliasing) {
    // A bright, feedback-heavy patch generates harmonics far above Nyquist.
    // Rendering at 44.1 kHz folds them back into the audible band; the 2x
    // oversampled high-quality path filters them before decimation. Compare
    // the energy in the 17-22 kHz region (dominated by folded harmonics).
    auto render = [](bool hq, std::vector<RetroRecomp::s16>& out) {
        RetroRecomp::Ym2612 ym;
        ym.init();
        ym.setSampleRate(44100);
        ym.setHighQuality(hq);
        setupYmChannel(ym, 0, 0x7F0, 7, false, 0x00); // highest block/fnum
        ym.write(0, 0xB0);
        ym.write(1, 0x3F); // feedback 7, algorithm 7
        ym.generate(out.data(), 8192);
    };
    std::vector<RetroRecomp::s16> plain(8192 * 2), hq(8192 * 2);
    render(false, plain);
    render(true, hq);

    auto hfRatio = [](const std::vector<RetroRecomp::s16>& buf) {
        double tot = 0.0, hf = 0.0;
        const int n = 4096;
        std::vector<double> re(n), im(n);
        for (int k = 0; k < n; ++k) { // Hann window
            const double w = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * k / n);
            re[k] = buf[(4096 + k) * 2] * w;
            im[k] = 0.0;
        }
        // Naive DFT only over the bands we need would be slow; do a full FFT.
        for (int s = 1; s < n; s <<= 1) {
            for (int k = 0; k < n; k += s << 1) {
                for (int j = 0; j < s; ++j) {
                    const double ang = -3.14159265358979323846 * j / s;
                    const double wr = std::cos(ang), wi = std::sin(ang);
                    const int a = k + j, b = a + s;
                    const double tr = re[b] * wr - im[b] * wi;
                    const double ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti;
                    re[a] += tr; im[a] += ti;
                }
            }
        }
        for (int k = 0; k < n / 2; ++k) {
            const double p = re[k] * re[k] + im[k] * im[k];
            tot += p;
            const double hz = k * 44100.0 / n;
            if (hz >= 17000.0) hf += p;
        }
        return hf / (tot + 1e-12);
    };
    const double plainHf = hfRatio(plain);
    const double hqHf = hfRatio(hq);
    std::printf("hf ratio plain=%.4f hq=%.4f\n", plainHf, hqHf);
    EXPECT_TRUE(hqHf < plainHf);
}

TEST(ym2612_dac_plays_without_keyon_or_pan) {
    // Sonic the Hedgehog's Z80 driver streams the SEGA voice sample with
    // only the $2B DAC-enable bit set: no CH6 key-on and no pan bits in
    // $B6. On hardware the DAC is audible (centred) in that state, so the
    // DAC path must not be gated on key-on or pan.
    RetroRecomp::Ym2612 ym;
    ym.init();
    ym.setSampleRate(48000);
    ym.write(0, 0x2B);
    ym.write(1, 0x80); // DAC enable
    ym.write(0, 0x2A);
    ym.write(1, 0xFF);
    ym.write(0, 0x2A);
    ym.write(1, 0x00);
    std::vector<RetroRecomp::s16> out(4800 * 2, 0);
    ym.generate(out.data(), 4800);
    EXPECT_TRUE(ym.dacSamples() > 0);
    EXPECT_TRUE(peakOf(out) > 1000);
}