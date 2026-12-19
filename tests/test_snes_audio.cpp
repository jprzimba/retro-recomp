#include "test_framework.h"
#include "snes/apu.h"
#include <cmath>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

void runCycles(SnesApu& apu, u32 cycles) { apu.runSpcCycles(cycles); }

bool waitPort(SnesApu& apu, int port, u8 value, u32 maxCycles = 200000) {
    for (u32 spent = 0; spent < maxCycles; spent += 16) {
        if (apu.readPort(port) == value) return true;
        runCycles(apu, 16);
    }
    return apu.readPort(port) == value;
}

// Uploads `program` through the SPC700 IPL boot protocol, using the same
// mailbox handshake as the main CPU, and returns true when execution starts.
bool uploadProgram(SnesApu& apu, u16 address, const std::vector<u8>& program) {
    for (u32 spent = 0; spent < 200000; spent += 16) {
        if (apu.readPort(0) == 0xAA && apu.readPort(1) == 0xBB) break;
        runCycles(apu, 16);
    }
    if (apu.readPort(0) != 0xAA || apu.readPort(1) != 0xBB) return false;
    apu.writePort(2, static_cast<u8>(address & 0xFF));
    apu.writePort(3, static_cast<u8>(address >> 8));
    apu.writePort(1, 1);
    apu.writePort(0, 0xCC);
    if (!waitPort(apu, 0, 0xCC)) return false;
    for (size_t i = 0; i < program.size(); ++i) {
        const u8 index = static_cast<u8>(i);
        apu.writePort(1, program[i]);
        apu.writePort(0, index);
        if (!waitPort(apu, 0, index)) return false;
    }
    const u8 term = static_cast<u8>(program.size() + 2);
    apu.writePort(2, static_cast<u8>(address & 0xFF));
    apu.writePort(3, static_cast<u8>(address >> 8));
    apu.writePort(1, 0);
    apu.writePort(0, term);
    return waitPort(apu, 0, term);
}

} // namespace

TEST(snes_dsp_brr_voice_generates_stereo_audio_and_bus_volume) {
    SnesDsp dsp;
    dsp.reset();
    std::vector<u8> aram(0x10000, 0);
    // Sample directory at $0200: source 0 starts/loops at $0300.
    aram[0x0200] = 0x00; aram[0x0201] = 0x03;
    aram[0x0202] = 0x00; aram[0x0203] = 0x03;
    // BRR block: shift 12, filter 0, End+Loop, positive nibbles.
    aram[0x0300] = 0xC3;
    for (int i = 0; i < 8; ++i) aram[0x0301 + i] = 0x77;
    dsp.writeReg(0x5D, 0x02);             // DIR -> $0200
    dsp.writeReg(0x6C, 0x20);             // FLG: echo writes off, unmuted
    dsp.writeReg(0x0C, 0x7F);             // MVOLL
    dsp.writeReg(0x1C, 0x7F);             // MVOLR
    dsp.writeReg(0x00, 0x7F);             // voice 0 volume L
    dsp.writeReg(0x01, 0x7F);             // voice 0 volume R
    dsp.writeReg(0x02, 0x00);             // PITCHL
    dsp.writeReg(0x03, 0x10);             // PITCHH -> $1000 = 32 kHz
    dsp.writeReg(0x04, 0x00);             // SRCN 0
    dsp.writeReg(0x05, 0x00);             // ADSR1: gain mode
    dsp.writeReg(0x07, 0x7F);             // GAIN: direct max level
    dsp.writeReg(0x4C, 0x01);             // KON voice 0
    s16 outL[256]{}, outR[256]{};
    int peak = 0;
    for (int i = 0; i < 256; ++i) {
        dsp.sample(aram, outL[i], outR[i]);
        peak = std::max(peak, std::abs(static_cast<int>(outL[i])));
        peak = std::max(peak, std::abs(static_cast<int>(outR[i])));
    }
    EXPECT_TRUE(peak > 1000);
    EXPECT_TRUE(outL[255] != 0 || outR[255] != 0);
    EXPECT_TRUE(dsp.samplesGenerated() == 256);

    // The looping sample belongs to the music bus: zeroing music silences it
    // while the effects bus stays at full scale.
    dsp.setBusVolumes(0, 100);
    dsp.writeReg(0x4C, 0x01);
    s16 silentL = 0, silentR = 0;
    int peakSilent = 0;
    for (int i = 0; i < 64; ++i) {
        dsp.sample(aram, silentL, silentR);
        peakSilent = std::max(peakSilent, std::abs(static_cast<int>(silentL)));
        peakSilent = std::max(peakSilent, std::abs(static_cast<int>(silentR)));
    }
    EXPECT_EQ(peakSilent, 0);

    // The same looping voice must not be silenced by zeroing effects; the
    // bus gains are independent.
    dsp.setBusVolumes(100, 0);
    dsp.writeReg(0x4C, 0x01);
    int peakMusic = 0;
    for (int i = 0; i < 64; ++i) {
        dsp.sample(aram, silentL, silentR);
        peakMusic = std::max(peakMusic, std::abs(static_cast<int>(silentL)));
        peakMusic = std::max(peakMusic, std::abs(static_cast<int>(silentR)));
    }
    EXPECT_TRUE(peakMusic > 1000);
}

TEST(snes_apu_ipl_upload_starts_spc700_program_and_port_output) {
    SnesApu apu;
    apu.reset();
    // Tiny SPC700 program at $0200:
    //   MOV A,#$5A ; MOV $F4,A ; BRA -2
    const std::vector<u8> program = {0xE8, 0x5A, 0xC4, 0xF4, 0x2F, 0xFE};
    EXPECT_TRUE(uploadProgram(apu, 0x0200, program));
    EXPECT_TRUE(apu.iplDone());
    EXPECT_EQ(apu.entryPoint(), 0x0200);
    EXPECT_EQ(apu.bytesUploaded(), static_cast<u32>(program.size()));
    runCycles(apu, 2000);
    EXPECT_EQ(apu.readPort(0), 0x5A);
    EXPECT_TRUE(apu.spc().pc() >= 0x0200 && apu.spc().pc() < 0x0210);
    // A short program still advances the DSP/timer clocks for the run.
    EXPECT_TRUE(apu.dspSamples() > 0);
}

TEST(snes_apu_ipl_upload_handles_index_first_writes_with_apu_sync_between) {
    // MK3/UMK3 write the progress index to $2140 first, then the data byte
    // to $2141 a few CPU instructions later. With per-instruction APU sync
    // the previous capture path latched the old $2141 byte before the data
    // store (JIT block timing masked it). The high-level IPL protocol must
    // wait for both port writes before consuming the byte.
    SnesApu apu;
    apu.reset();
    const std::vector<u8> program = {0xE8, 0x5A, 0xC4, 0xF4, 0x2F, 0xFE}; // MOV A,#$5A; MOV $F4,A; BRA -2
    for (u32 spent = 0; spent < 200000; spent += 16) {
        if (apu.readPort(0) == 0xAA && apu.readPort(1) == 0xBB) break;
        runCycles(apu, 16);
    }
    EXPECT_EQ(apu.readPort(0), 0xAA);
    EXPECT_EQ(apu.readPort(1), 0xBB);
    apu.writePort(2, 0x00);
    apu.writePort(3, 0x02);
    apu.writePort(1, 0x01);
    apu.writePort(0, 0xCC);
    EXPECT_TRUE(waitPort(apu, 0, 0xCC));
    for (size_t i = 0; i < program.size(); ++i) {
        const u8 index = static_cast<u8>(i);
        apu.writePort(0, index);   // index first
        runCycles(apu, 64);        // SPC polls while $2141 still holds the old byte
        apu.writePort(1, program[i]);
        EXPECT_TRUE(waitPort(apu, 0, index));
    }
    const u8 term = static_cast<u8>(program.size() + 2);
    apu.writePort(2, 0x00);
    apu.writePort(3, 0x02);
    apu.writePort(1, 0x00);
    apu.writePort(0, term);
    EXPECT_TRUE(waitPort(apu, 0, term));
    EXPECT_TRUE(apu.iplDone());
    EXPECT_EQ(apu.entryPoint(), 0x0200);
    EXPECT_EQ(apu.bytesUploaded(), static_cast<u32>(program.size()));
    runCycles(apu, 2000);
    EXPECT_EQ(apu.readPort(0), 0x5A);
    EXPECT_EQ(apu.spc().pc() >= 0x0200 && apu.spc().pc() < 0x0210, true);
}

TEST(snes_apu_control_input_reset_preserves_output_ports) {
    SnesApu apu;
    apu.reset();
    // MOV A,#$5A ; MOV $F4,A ; MOV A,#$31 ; MOV $F1,A
    // wait: MOV A,$FD ; BEQ wait ; MOV $F5,A ; BRA self
    // The CONTROL write sets bits 4-5 (reset CPUIO input latches) while
    // enabling timer 0. Hardware preserves the SPC->CPU output latch ($F4),
    // so the marker written before the CONTROL write must remain readable;
    // timer 0 must also start incrementing T0OUT.
    const std::vector<u8> program = {
        0xE8, 0x5A, 0xC4, 0xF4, 0xE8, 0x31, 0xC5, 0xF1, 0x00,
        0xE4, 0xFD, 0xF0, 0xFC, 0xC4, 0xF5, 0x2F, 0xFE};
    EXPECT_TRUE(uploadProgram(apu, 0x0200, program));
    runCycles(apu, 60000);
    EXPECT_EQ(apu.readPort(0), 0x5A);
    EXPECT_TRUE(apu.readPort(1) != 0);
    EXPECT_TRUE(apu.spc().pc() >= 0x0200 && apu.spc().pc() < 0x0220);
}
