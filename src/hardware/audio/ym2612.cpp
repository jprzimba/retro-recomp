#include "hardware/audio/ym2612.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace md {

namespace {
// YM2612 operator multiply factors (0 means 0.5).
constexpr float kMul[16] = {
    0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f,
    8.0f, 9.0f, 10.0f, 10.0f, 12.0f, 12.0f, 15.0f, 15.0f
};

// Envelope rate (0-31) to attenuation increment per sample, in 1/1024 of an
// attenuation step. The hardware doubles the envelope period every four rate
// steps, so rate 31 traverses the whole range in ~128 samples while rate 7
// takes ~8000. Rate 0 never advances.
inline int rateIncrement(int rate) {
    if (rate <= 0) return 0;
    const int shift = (31 - rate) >> 2; // 0 (fastest) .. 7 (slowest)
    return std::max(1, 1024 >> shift);
}

// Attenuation (10-bit, 0.09375 dB per step, i.e. 96 dB range) to linear gain in
// 1.15 fixed point. The chip attenuates exponentially, not linearly: a total
// level of 0x20 is -24 dB, not -6 dB. A linear ramp made quiet operators (drums,
// bass) far too loud relative to carriers and broke the balance of every patch;
// with the exponential curve the hardware-programmed levels are reproduced.
inline s32 attToGain(int att) {
    static const auto table = [] {
        std::array<s32, 1024> t{};
        for (int i = 0; i < 1024; ++i)
            t[i] = static_cast<s32>(std::lround(std::pow(2.0, -static_cast<double>(i) / 64.0) * 32768.0));
        return t;
    }();
    if (att < 0) att = 0;
    if (att > 1023) att = 1023;
    return table[att];
}

// Algorithm routing: bit 1 = op2, bit 2 = op3, bit 3 = op4.
// 0: 1->2->3->4   1: (1+2)->3->4   2: (1+(2->3))->4   3: ((1->2)+3)->4
// 4: (1->2)+3+4   5: (1->2)+(1->3)+(1->4)   6: (1->2)+(1->3)+4   7: 1+2+3+4
constexpr u8 kMod1[8] = {0x2, 0x4, 0x8, 0x2, 0x2, 0xE, 0x6, 0x0};
constexpr u8 kMod2[8] = {0x4, 0x4, 0x4, 0x8, 0x0, 0x0, 0x0, 0x0};
constexpr u8 kMod3[8] = {0x8, 0x8, 0x8, 0x8, 0x8, 0x0, 0x0, 0x0};
constexpr u8 kCarry1[8] = {0, 0, 0, 0, 0, 0, 0, 1};
constexpr u8 kCarry2[8] = {0, 0, 0, 0, 1, 1, 1, 1};
constexpr u8 kCarry3[8] = {0, 0, 0, 0, 0, 1, 1, 1};
constexpr s32 kModScale = 6144; // full-scale modulator -> ~3 cycles phase offset (calibrated against Fusion)

// Soft-knee limiter: keeps loud passages below full scale instead of hard
// clipping (which is audible as "estouro" on dense FM chords).
inline s16 softLimit(s32 x) {
    constexpr s32 knee = 20000;
    if (x > knee) x = knee + (x - knee) / 3;
    else if (x < -knee) x = -knee + (x + knee) / 3;
    return static_cast<s16>(std::clamp(x, -32767, 32767));
}
}

void Ym2612::init(u32 clock) {
    clock_ = clock;
    reset();
}

void Ym2612::reset() {
    for (auto& bank : reg_) bank.fill(0);
    address_[0] = address_[1] = 0;
    dacCount_ = 0;
    dacLast_ = 0x80;
    dacWrites_ = 0;
    writes_ = 0;
    keyOnWrites_ = 0;
    keyOnChannel_.fill(0);
    ch_ = {};
    ops_ = {};
    status_ = 0;
    timerACounter_ = timerBCounter_ = 0;
    timerAPeriod_ = timerBPeriod_ = 0;
    timerAEnabled_ = timerBEnabled_ = false;
    irq_ = false;
    sampleCounter_ = 0;
}

u8 Ym2612::opReg(u32 channel, u32 op, u8 base) const {
    const u32 bank = (channel >= 3) ? 1u : 0u;
    // Register order is S1, S3, S2, S4: operator offsets 0, 8, 4, 12.
    const u32 offset = ((op & 1u) << 3) | ((op >> 1) << 2);
    return reg_[bank][static_cast<size_t>(base) + offset + (channel % 3)];
}

void Ym2612::write(u32 port, u8 value) {
    const u32 bank = (port >> 1) & 1u;
    if ((port & 1u) == 0) {
        address_[bank] = value;
        return;
    }
    const u8 addr = address_[bank];
    ++writes_;
    ++regWriteCount_[addr];
    if (addr == 0x28) ++keyOnWrites_;
    // 0x30-0x9F are banked operator registers and 0xA0-0xB6 are banked
    // per-channel registers; 0x00-0x2F are globals that only exist in bank 0.
    if (addr >= 0x30) {
        reg_[bank][addr] = value;
    } else {
        reg_[0][addr] = value;
    }

    switch (addr) {
    case 0x24:
        timerAPeriod_ = (timerAPeriod_ & 0x003) | (static_cast<u32>(value) << 2);
        break;
    case 0x25:
        timerAPeriod_ = (timerAPeriod_ & 0x3FC) | (value & 0x03);
        break;
    case 0x26:
        timerBPeriod_ = value;
        break;
    case 0x27:
        timerAEnabled_ = (value & 0x01) != 0;
        timerBEnabled_ = (value & 0x02) != 0;
        if (value & 0x10) status_ &= static_cast<u8>(~0x01);
        if (value & 0x20) status_ &= static_cast<u8>(~0x02);
        break;
    case 0x28: {
        // Key-on/off: bits 7-4 select the operators (S1..S4) and bits 2-0 the
        // channel. The channel field is not linear: 0,1,2 are channels 1-3 and
        // 4,5,6 are channels 4-6 (3 and 7 are unused). Treating it linearly
        // shifts every upper channel by one and drops channel 6 entirely.
        const u32 code = value & 0x07;
        u32 channel;
        if (code < 3) channel = code;
        else if (code >= 4 && code <= 6) channel = code - 1;
        else break;
        keyOn(channel, static_cast<u8>((value >> 4) & 0x0F));
        break;
    }
    default:
        break;
    }

    if (addr == 0x2A && dacCount_ < dacFifo_.size()) {
        dacFifo_[dacCount_++] = value;
        ++dacWrites_;
    }

    // Frequency / block / algorithm / pan registers (banked per channel).
    int channel = -1;
    if (addr >= 0xA0 && addr <= 0xA2) channel = static_cast<int>(bank) * 3 + (addr - 0xA0);
    else if (addr >= 0xA4 && addr <= 0xA6) channel = static_cast<int>(bank) * 3 + (addr - 0xA4);
    else if (addr >= 0xB0 && addr <= 0xB2) channel = static_cast<int>(bank) * 3 + (addr - 0xB0);
    else if (addr >= 0xB4 && addr <= 0xB6) channel = static_cast<int>(bank) * 3 + (addr - 0xB4);
    if (channel >= 0) updateChannel(static_cast<u32>(channel));
}

u8 Ym2612::read(u32) {
    return status_;
}

int Ym2612::activeChannels() const {
    int n = 0;
    for (const auto& c : ch_) if (c.keyOn) ++n;
    return n;
}

void Ym2612::updateChannel(u32 channel) {
    if (channel >= 6) return;
    Channel& c = ch_[channel];
    const u32 bank = (channel >= 3) ? 1u : 0u;
    const u32 k = channel % 3;
    const u32 fnumLow = reg_[bank][0xA0 + k];
    const u32 fnumHigh = reg_[bank][0xA4 + k];
    const u8 bAlg = reg_[bank][0xB0 + k];
    const u8 bPan = reg_[bank][0xB4 + k];
    c.algorithm = bAlg & 0x07;
    c.feedback = (bAlg >> 3) & 0x07;
    c.panL = (bPan & 0x80) ? 1 : 0;
    c.panR = (bPan & 0x40) ? 1 : 0;
    const u32 prevFnum = c.fnum;
    const u8 prevBlock = c.block;
    c.fnum = (fnumLow & 0xFF) | ((fnumHigh & 0x07) << 8);
    c.block = static_cast<u8>((fnumHigh >> 3) & 0x07);
    if (c.fnum != prevFnum || c.block != prevBlock) ++channelPitchChanges_[channel];
    const double clock = static_cast<double>(clock_);
    const double freq = static_cast<double>(c.fnum) * clock /
                        (144.0 * std::pow(2.0, 20.0 - static_cast<double>(c.block)));
    c.baseInc = static_cast<u32>(std::max(0.0, freq) * 16777216.0 /
                                 static_cast<double>(sampleRate_ ? sampleRate_ : 48000));
}

void Ym2612::keyOn(u32 channel, u8 opMask) {
    if (channel >= 6) return;
    Channel& c = ch_[channel];
    c.keyOn = opMask;
    if (opMask == 0) {
        // All operator bits clear keys the whole channel off.
        for (u32 o = 0; o < 4; ++o) {
            Operator& op = ops_[opIndex(channel, o)];
            op.state = 3; // release
            op.key = 0;
        }
        return;
    }
    c.fbPrev[0] = c.fbPrev[1] = 0;
    ++keyOnChannel_[channel];
    for (u32 o = 0; o < 4; ++o) {
        if (!(opMask & (1u << o))) continue;
        Operator& op = ops_[opIndex(channel, o)];
        // Only a silent (idle) operator starts from zero phase and maximum
        // attenuation. Retriggering a sounding operator keeps its phase and
        // envelope so it does not click.
        if (op.state == 0) {
            op.phase = 0;
            op.env = 1023;
            op.out = 0;
        }
        op.state = 1;      // attack
        op.key = 1;
    }
}

s32 Ym2612::renderOperator(u32 channel, u32 opIndexValue, s32 phaseMod) {
    Operator& op = ops_[opIndex(channel, opIndexValue)];
    if (op.state == 0) return 0;
    updateEnvelope(op, channel, opIndexValue);
    if (op.state == 0) return 0;
    const int mul = opReg(channel, opIndexValue, 0x30) & 0x0F;
    op.phase += static_cast<u32>(static_cast<double>(ch_[channel].baseInc) * kMul[mul]);
    const int tl = opReg(channel, opIndexValue, 0x40) & 0x7F;
    // Total attenuation: envelope (1/1024 of 96 dB) plus total level
    // (0.75 dB per step = 8 envelope units).
    int att = op.env + tl * 8;
    if (att > 1023) att = 1023;
    const s32 phase = static_cast<s32>(op.phase) + phaseMod;
    const s32 sine14 = sine(phase) >> 2;               // ~14-bit operator
    const s32 wave = (sine14 * attToGain(att)) >> 15;   // exponential output
    op.out = wave;
    return wave;
}

void Ym2612::updateEnvelope(Operator& op, u32 channel, u32 opIndexValue) {
    // Envelope attenuation is 10-bit (0 = loud, 1023 = -96 dB). The rate
    // increment is expressed in 1/1024 of one attenuation step, so the effective
    // speed doubles every four rate steps like the hardware.
    auto advance = [&](int rate) -> int {
        const int inc = rateIncrement(rate) * 4;
        if (!inc) return 0;
        op.envAcc += inc;
        int steps = 0;
        while (op.envAcc >= 1024) { op.envAcc -= 1024; ++steps; }
        return steps;
    };
    switch (op.state) {
    case 1: { // attack
        const int ar = opReg(channel, opIndexValue, 0x50) & 0x1F;
        op.env -= advance(ar);
        if (op.env <= 0) { op.env = 0; op.state = 2; }
        break;
    }
    case 2: { // decay to sustain
        const int dr = opReg(channel, opIndexValue, 0x60) & 0x1F;
        const int sl = (opReg(channel, opIndexValue, 0x80) >> 4) & 0x0F;
        // Sustain level steps are 3 dB (32 envelope units); 15 is silence.
        const int sustain = (sl >= 15) ? 1023 : sl * 32;
        if (op.env < sustain) {
            op.env += advance(dr);
            if (op.env > sustain) op.env = sustain;
        }
        break;
    }
    case 3: { // release
        const int rr = opReg(channel, opIndexValue, 0x80) & 0x0F;
        op.env += advance(rr);
        if (op.env >= 1023) { op.env = 1023; op.state = 0; }
        break;
    }
    default:
        break;
    }
}

void Ym2612::tickTimers() {
    if (timerAEnabled_) {
        timerACounter_++;
        if (timerACounter_ >= (timerAPeriod_ + 1) * 16) {
            timerACounter_ = 0;
            status_ |= 0x01;
            irq_ = true;
        }
    }
    if (timerBEnabled_) {
        timerBCounter_++;
        if (timerBCounter_ >= (timerBPeriod_ + 1) * 256) {
            timerBCounter_ = 0;
            status_ |= 0x02;
            irq_ = true;
        }
    }
}

void Ym2612::generate(s16* outStereo, int frames) {
    static const bool noDac = std::getenv("MD_NO_DAC") != nullptr;
    const u32 dacWrites = dacCount_;
    auto dacAt = [&](int index) -> u8 {
        if (dacWrites == 0) return dacLast_;
        u32 idx = static_cast<u32>((static_cast<u64>(static_cast<u32>(index)) * dacWrites) /
                                   static_cast<u32>(frames));
        if (idx >= dacWrites) idx = dacWrites - 1;
        return dacFifo_[idx];
    };
    for (int i = 0; i < frames; ++i) {
        s32 mixL = 0, mixR = 0;
        for (u32 c = 0; c < 6; ++c) {
            Channel& ch = ch_[c];
            bool anyActive = ch.keyOn != 0;
            if (!anyActive) {
                for (u32 o = 0; o < 4; ++o) {
                    if (ops_[opIndex(c, o)].state != 0) { anyActive = true; break; }
                }
            }
            if (!anyActive) continue;

            // Channel 6 in DAC mode outputs the DAC signal captured during this
            // line instead of the FM operators. The DAC is unsigned 8-bit with
            // 0x80 as midpoint; key-off mutes it so it cannot latch as DC.
            if (c == 5 && dacEnabled() && !noDac) {
                if (ch.keyOn) {
                    const s32 dac = (static_cast<s32>(dacAt(i)) - 128) * 64 * sfxGain_ / 100;
                    dacEnergy_ += static_cast<unsigned long long>(dac < 0 ? -dac : dac);
                    ++dacSamples_;
                    if (ch.panL) mixL += dac;
                    if (ch.panR) mixR += dac;
                }
                continue;
            }

            const u32 alg = ch.algorithm & 0x07;
            s32 modIn[4] = {0, 0, 0, 0};
            s32 carrier = 0;

            // Operator 1 (with self-feedback) and the algorithm routing.
            const s32 fb = (ch.fbPrev[0] + ch.fbPrev[1]) / 2;
            const s32 fbMod = ch.feedback ? fb * static_cast<s32>(ch.feedback) * 48 : 0;
            const s32 o1 = renderOperator(c, 0, modIn[0] + fbMod);
            ch.fbPrev[0] = ch.fbPrev[1];
            ch.fbPrev[1] = o1;
            if (kMod1[alg] & 0x2) modIn[1] += o1 * kModScale;
            if (kMod1[alg] & 0x4) modIn[2] += o1 * kModScale;
            if (kMod1[alg] & 0x8) modIn[3] += o1 * kModScale;
            if (kCarry1[alg]) carrier += o1;

            const s32 o2 = renderOperator(c, 1, modIn[1]);
            if (kMod2[alg] & 0x4) modIn[2] += o2 * kModScale;
            if (kMod2[alg] & 0x8) modIn[3] += o2 * kModScale;
            if (kCarry2[alg]) carrier += o2;

            const s32 o3 = renderOperator(c, 2, modIn[2]);
            if (kMod3[alg] & 0x8) modIn[3] += o3 * kModScale;
            if (kCarry3[alg]) carrier += o3;

            carrier += renderOperator(c, 3, modIn[3]);
            const int groupGain = (c < 4) ? musicGain_ : sfxGain_;
            if (groupGain != 100) carrier = carrier * groupGain / 100;
            channelEnergy_[c] += static_cast<unsigned long long>(carrier < 0 ? -carrier : carrier);
            const int mag = carrier < 0 ? -carrier : carrier;
            if (mag > channelPeak_[c]) channelPeak_[c] = mag;
            ++channelSamples_[c];
            if (ch.panL) mixL += carrier;
            if (ch.panR) mixR += carrier;
        }
        // No extra make-up gain: the corrected banked register mapping now
        // produces full-level carriers, so the raw sum already has headroom.
        // Make-up gain restores the headroom lost to the (now exponential)
        // operator attenuation; the soft limiter still catches dense passages.
        outStereo[i * 2] = softLimit(mixL * 2);
        outStereo[i * 2 + 1] = softLimit(mixR * 2);
        tickTimers();
    }
    if (dacWrites > 0) {
        dacLast_ = dacFifo_[dacWrites - 1];
        dacCount_ = 0;
    }
}

int Ym2612::sine(s32 phase) const {
    static const s16 table[256] = {
        0,804,1608,2410,3212,4011,4808,5602,6393,7179,7962,8739,9512,10278,11039,11793,
        12540,13279,14010,14732,15447,16151,16846,17530,18205,18868,19520,20160,20787,21403,22005,22595,
        23170,23732,24279,24812,25330,25832,26319,26790,27245,27684,28106,28511,28898,29269,29622,29956,
        30273,30572,30853,31114,31357,31581,31786,31971,32138,32285,32413,32521,32610,32679,32729,32760,
        32767,32729,32679,32610,32521,32413,32285,32138,31971,31786,31581,31357,31114,30853,30572,30273,
        29956,29622,29269,28898,28511,28106,27684,27245,26790,26319,25832,25330,24812,24279,23732,23170,
        22595,22005,21403,20787,20160,19520,18868,18205,17530,16846,16151,15447,14732,14010,13279,12540,
        11793,11039,10278,9512,8739,7962,7179,6393,5602,4808,4011,3212,2410,1608,804,0,
        -804,-1608,-2410,-3212,-4011,-4808,-5602,-6393,-7179,-7962,-8739,-9512,-10278,-11039,-11793,-12540,
        -13279,-14010,-14732,-15447,-16151,-16846,-17530,-18205,-18868,-19520,-20160,-20787,-21403,-22005,-22595,-23170,
        -23732,-24279,-24812,-25330,-25832,-26319,-26790,-27245,-27684,-28106,-28511,-28898,-29269,-29622,-29956,-30273,
        -30572,-30853,-31114,-31357,-31581,-31786,-31971,-32138,-32285,-32413,-32521,-32610,-32679,-32729,-32760,-32767,
        -32767,-32729,-32679,-32610,-32521,-32413,-32285,-32138,-31971,-31786,-31581,-31357,-31114,-30853,-30572,-30273,
        -29956,-29622,-29269,-28898,-28511,-28106,-27684,-27245,-26790,-26319,-25832,-25330,-24812,-24279,-23732,-23170,
        -22595,-22005,-21403,-20787,-20160,-19520,-18868,-18205,-17530,-16846,-16151,-15447,-14732,-14010,-13279,-12540,
        -11793,-11039,-10278,-9512,-8739,-7962,-7179,-6393,-5602,-4808,-4011,-3212,-2410,-1608,-804,0
    };
    return table[(phase >> 16) & 0xFF];
}

} // namespace md
