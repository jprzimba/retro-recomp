#pragma once
// YM2612 (YM3438) six-channel FM synthesizer (register-compatible model).
// Implements the banked register interface, per-operator phase synthesis, the
// hardware envelope-generator rate tables (driven at the chip's internal
// clock/144/3 sub-rate), six channels, pan, DAC channel and timers. The FM
// operator interconnection follows the documented algorithms. See docs/AUDIO.md.
#include "common/types.h"
#include <algorithm>
#include <array>

namespace RetroRecomp {

class Ym2612 {
public:
    void init(u32 clock = 7670453);
    void reset();
    // High-quality mode: render the FM operators at 2x the output rate and
    // decimate with a half-band filter, which suppresses the aliasing that
    // direct 44.1 kHz rendering folds back into the audible band.
    void setHighQuality(bool on) { highQuality_ = on; }
    bool highQuality() const { return highQuality_; }
    void write(u32 port, u8 value);
    u8 read(u32 port);
    // Generate interleaved stereo samples (48 kHz nominal).
    void generate(s16* outStereo, int frames);
    void setSampleRate(u32 rate) { sampleRate_ = rate; }
    u32 sampleRate() const { return sampleRate_; }
    bool irqPending() const { return irq_; }
    // Clear both timer flags and deassert the IRQ line (acknowledge-clear
    // delivery mode; see machine.cpp MD_YM_IRQ=2).
    void clearTimerFlags() {
        status_ &= static_cast<u8>(~0x03);
        irq_ = false;
    }
    void clearIrq() { irq_ = false; }
    // Advance timer A/B by one chip sample (clock/144).
    void tickTimers();
    bool dacEnabled() const { return (reg_[0][0x2B] & 0x80) != 0; }
    int activeChannels() const;
    unsigned long long dacWrites() const { return dacWrites_; }
    unsigned long long writes() const { return writes_; }
    unsigned long long keyOnWrites() const { return keyOnWrites_; }
    unsigned long long keyOnChannel(u32 ch) const { return ch < 6 ? keyOnChannel_[ch] : 0; }
    // Diagnostics: accumulated |carrier| per channel and |DAC| energy.
    unsigned long long channelEnergy(u32 ch) const { return ch < 6 ? channelEnergy_[ch] : 0; }
    unsigned long long channelSamples(u32 ch) const { return ch < 6 ? channelSamples_[ch] : 0; }
    int channelPeak(u32 ch) const { return ch < 6 ? channelPeak_[ch] : 0; }
    u32 channelPitchChanges(u32 ch) const { return ch < 6 ? channelPitchChanges_[ch] : 0; }
    unsigned long long dacEnergy() const { return dacEnergy_; }
    unsigned long long dacSamples() const { return dacSamples_; }
    u8 channelPan(u32 ch) const { return ch < 6 ? static_cast<u8>(ch_[ch].panL | (ch_[ch].panR << 1)) : 0; }
    u8 channelAlgorithm(u32 ch) const { return ch < 6 ? ch_[ch].algorithm : 0; }
    const std::array<u32, 0x100>& registerWriteCounts() const { return regWriteCount_; }
    u8 regValue(u8 addr) const { return reg_[0][addr]; }
    // Per-operator diagnostics.
    u8 operatorReg(u32 ch, u32 op, u8 base) const { return opReg(ch, op, base); }
    int operatorEnv(u32 ch, u32 op) const { return (ch < 6 && op < 4) ? ops_[ch * 4 + op].env : 0; }
    int operatorState(u32 ch, u32 op) const { return (ch < 6 && op < 4) ? ops_[ch * 4 + op].state : 0; }
    // Per-group gains (0-100). Channels 1-4 are treated as music, channels 5-6
    // and the DAC as the effects group (the Shinobi III driver adds effect
    // key-ons on the last two FM channels).
    void setVolumes(int musicPercent, int sfxPercent) {
        musicGain_ = std::clamp(musicPercent, 0, 100);
        sfxGain_ = std::clamp(sfxPercent, 0, 100);
    }

private:
    struct Operator {
        u32 phase = 0;
        int env = 1023;   // attenuation: 0 = loud, 1023 = -96 dB (silent)
        int state = 0;    // 0 off, 1 release, 2 sustain, 3 decay, 4 attack
        u8 key = 0;
        s32 out = 0;      // last output, used by FM modulation/feedback
        // DT1 detune: absolute phase-increment offset (24-bit phase units per
        // sample) for multiplier 1.0, added before the multiplier like the
        // hardware. Recomputed on frequency/DT1 register writes.
        double detune = 0.0;
    };
    struct Channel {
        u32 fnum = 0;
        u32 baseInc = 0;  // phase increment for multiplier 1.0
        u8 block = 0;
        u8 kcode = 0;     // keycode (block*4 + fnum key fraction), DT1 index
        u8 algorithm = 0;
        u8 feedback = 0;
        u8 panL = 0, panR = 0;
        u8 keyOn = 0;
        s32 fbPrev[2] = {0, 0};
    };
    void keyOn(u32 channel, u8 opMask);
    void updateChannel(u32 channel);
    void advanceEgTick();
    void advanceOperatorEg(u32 channel, u32 op, Operator& operand);
    s32 renderOperator(u32 channel, u32 op, s32 phaseMod);
    u8 opReg(u32 channel, u32 op, u8 base) const;
    static u32 opIndex(u32 channel, u32 op) { return channel * 4 + op; }
    int sine(s32 phase) const;

    std::array<std::array<u8, 0x100>, 2> reg_{}; // bank 0: ch1-3, bank 1: ch4-6
    std::array<u8, 2> address_{};
    std::array<u8, 64> dacFifo_{}; // DAC writes captured during the current line
    u32 dacCount_ = 0;
    u8 dacLast_ = 0x80;
    // Running estimate of the DAC output level (0..255 code units) for
    // the AC-coupling high-pass below; starts at the 0x80 midpoint.
    double dacDc_ = 128.0;
    unsigned long long dacWrites_ = 0;
    unsigned long long writes_ = 0;
    unsigned long long keyOnWrites_ = 0;
    std::array<unsigned long long, 6> keyOnChannel_{};
    int musicGain_ = 100;
    int sfxGain_ = 100;
    std::array<Channel, 6> ch_{};
    std::array<Operator, 24> ops_{};
    std::array<unsigned long long, 6> channelEnergy_{};
    std::array<unsigned long long, 6> channelSamples_{};
    std::array<int, 6> channelPeak_{};
    std::array<u32, 6> channelPitchChanges_{};
    unsigned long long dacEnergy_ = 0;
    unsigned long long dacSamples_ = 0;
    std::array<u32, 0x100> regWriteCount_{};
    u8 status_ = 0;
    u32 clock_ = 7670453;
    u32 sampleRate_ = 48000;
    // Timer A counts chip samples and reloads with (1024 - TA); timer B counts
    // chip samples and reloads with (256 - TB) * 16. Both follow the YM2612
    // register semantics used by Genesis Plus GX (verified on real hardware).
    s32 timerACounter_ = 0;
    s32 timerBCounter_ = 0;
    s32 timerAReload_ = 1024;
    s32 timerBReload_ = 256 * 16;
    u32 timerAPeriod_ = 0;
    u32 timerBPeriod_ = 0;
    u8 timerMode_ = 0;
    bool timerALoad_ = false;
    bool timerBLoad_ = false;
    bool timerAIrq_ = false;
    bool timerBIrq_ = false;
    bool irq_ = false;
    u32 sampleCounter_ = 0;
    unsigned long long genSamples_ = 0; // output frames generated (diagnostics)
    u32 egCounter_ = 0;    // shared 12-bit envelope-generator counter (skips 0)
    double egAccum_ = 0.0; // fractional EG ticks owed at the output rate
    double timerAccum_ = 0.0; // fractional chip samples owed at the output rate
    bool highQuality_ = false;
    u32 phaseDiv_ = 1;     // phase increment divisor (2 in high-quality mode)
    // Half-band-ish anti-alias FIR used to decimate the 2x oversampled stream
    // back to the output rate (63 taps, Kaiser window).
    static constexpr int kHqTaps = 63;
    std::array<double, kHqTaps> hqCoeffs_{};
    std::array<s32, 64> hqRingL_{};
    std::array<s32, 64> hqRingR_{};
    u32 hqPos_ = 0;
    u32 hqRate_ = 0;       // sample rate the coefficients were designed for
    void prepareHqFilter();
};

} // namespace RetroRecomp
