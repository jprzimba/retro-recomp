#pragma once
// YM2612 (YM3438) six-channel FM synthesizer (register-compatible model).
// Implements the banked register interface, per-operator phase/envelope
// synthesis, six channels, pan, DAC channel and timers. It is deliberately
// simplified: the FM operator interconnection is approximated by an additive
// operator mix and envelopes are rate-approximated. See docs/AUDIO.md.
#include "common/types.h"
#include <algorithm>
#include <array>

namespace md {

class Ym2612 {
public:
    void init(u32 clock = 7670453);
    void reset();
    void write(u32 port, u8 value);
    u8 read(u32 port);
    // Generate interleaved stereo samples (48 kHz nominal).
    void generate(s16* outStereo, int frames);
    void setSampleRate(u32 rate) { sampleRate_ = rate; }
    u32 sampleRate() const { return sampleRate_; }
    bool irqPending() const { return irq_; }
    void clearIrq() { irq_ = false; }
    // Advance timers by the duration of one output sample.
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
        int envAcc = 0;   // fractional envelope accumulator (1/1024 step units)
        int state = 0;    // 0 idle, 1 attack, 2 decay/sustain, 3 release
        u8 key = 0;
        s32 out = 0;      // last output, used by FM modulation/feedback
    };
    struct Channel {
        u32 fnum = 0;
        u32 baseInc = 0;  // phase increment for multiplier 1.0
        u8 block = 0;
        u8 algorithm = 0;
        u8 feedback = 0;
        u8 panL = 0, panR = 0;
        u8 keyOn = 0;
        s32 fbPrev[2] = {0, 0};
    };
    void keyOn(u32 channel, u8 opMask);
    void updateChannel(u32 channel);
    void updateEnvelope(Operator& op, u32 channel, u32 opIndex);
    s32 renderOperator(u32 channel, u32 op, s32 phaseMod);
    u8 opReg(u32 channel, u32 op, u8 base) const;
    static u32 opIndex(u32 channel, u32 op) { return channel * 4 + op; }
    int sine(s32 phase) const;

    std::array<std::array<u8, 0x100>, 2> reg_{}; // bank 0: ch1-3, bank 1: ch4-6
    std::array<u8, 2> address_{};
    std::array<u8, 64> dacFifo_{}; // DAC writes captured during the current line
    u32 dacCount_ = 0;
    u8 dacLast_ = 0x80;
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
    u32 timerACounter_ = 0;
    u32 timerBCounter_ = 0;
    u32 timerAPeriod_ = 0;
    u32 timerBPeriod_ = 0;
    bool timerAEnabled_ = false;
    bool timerBEnabled_ = false;
    bool irq_ = false;
    u32 sampleCounter_ = 0;
};

} // namespace md
