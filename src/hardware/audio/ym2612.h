#pragma once
// YM2612 (YM3438) six-channel FM synthesizer, simplified but functional.
// Implements register interface, 4-operator FM with 8 algorithms, envelopes,
// LFO tremolo/vibrato approximation, DAC channel and timers. Cycle-exact
// envelope/phase behavior is not claimed; see docs/AUDIO.md.
#include "common/types.h"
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
    bool dacEnabled() const { return (reg_[0x2B] & 0x80) != 0; }
    int activeChannels() const;

private:
    struct Operator {
        u32 phase = 0;
        u32 phaseInc = 0;
        s32 out = 0;
        s32 prev = 0;
        int env = 0x7F;   // attenuation, 127 = silent
        int state = 0;    // 0 attack, 1 decay, 2 sustain, 3 release
        u8 key = 0;
    };
    struct Channel {
        Operator op[4];
        u32 fnum = 0;
        u8 block = 0;
        u8 algorithm = 0;
        u8 feedback = 0;
        u8 panL = 1, panR = 1;
        u8 keyOn = 0;
        s32 fbMemory[2] = {0, 0};
        bool dacMode = false;
    };
    static u32 opOffset(u32 channel, u32 op) { return channel * 4 + op; }
    void keyOn(u32 channel, bool on);
    s32 operatorOutput(u32 channel, u32 op, s32 mod);
    void updateEnvelope(Operator& op, u32 channel, u32 opIndex);
    void updatePhase(Operator& op, u32 channel, u32 opIndex);
    int sine(s32 phase) const;

    std::array<u8, 0x100> reg_{};
    std::array<Channel, 6> ch_{};
    std::array<Operator, 24> ops_{};
    u8 address_ = 0;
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
    u32 lfoPhase_ = 0;
    u32 sampleCounter_ = 0;
};

} // namespace md
