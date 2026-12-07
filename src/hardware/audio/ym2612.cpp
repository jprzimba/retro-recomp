#include "hardware/audio/ym2612.h"
#include <algorithm>

namespace md {

void Ym2612::init(u32 clock) {
    clock_ = clock;
    reset();
}

void Ym2612::reset() {
    reg_.fill(0);
    ch_ = {};
    ops_ = {};
    address_ = 0;
    status_ = 0;
    timerACounter_ = timerBCounter_ = 0;
    timerAPeriod_ = timerBPeriod_ = 0;
    timerAEnabled_ = timerBEnabled_ = false;
    irq_ = false;
    lfoPhase_ = 0;
    sampleCounter_ = 0;
}

void Ym2612::write(u32 port, u8 value) {
    if (port == 0) {
        address_ = value;
        return;
    }
    if (address_ >= reg_.size()) return;
    reg_[address_] = value;
    if (address_ == 0x27) {
        timerAEnabled_ = (value & 0x01) != 0;
        timerBEnabled_ = (value & 0x02) != 0;
        if (value & 0x10) status_ &= static_cast<u8>(~0x01);
        if (value & 0x20) status_ &= static_cast<u8>(~0x02);
    } else if (address_ == 0x24) {
        timerAPeriod_ = (timerAPeriod_ & 0x03) | (value << 2);
    } else if (address_ == 0x25) {
        timerAPeriod_ = (timerAPeriod_ & 0x3FC) | (value & 0x03);
    } else if (address_ == 0x26) {
        timerBPeriod_ = value;
    } else if (address_ == 0x28) {
        u32 ch = value & 7;
        if (ch >= 1 && ch <= 6) keyOn(ch - 1, (value & 0xF0) != 0);
    } else if (address_ >= 0x30 && address_ <= 0x9F) {
        // Operator parameter registers are read directly in the synth.
    } else if (address_ >= 0xA0 && address_ <= 0xA6) {
        u32 ch = (address_ & 7);
        if (ch < 3) ch_ [ch].fnum = (ch_[ch].fnum & 0x700) | value;
    } else if (address_ >= 0xA4 && address_ <= 0xA6) {
        // handled above for channels 3-6 mapping
    } else if (address_ >= 0xA8 && address_ <= 0xAE) {
        u32 ch = (address_ & 7) - 1;
        if (ch < 3) ch_ [ch + 3].fnum = (ch_[ch + 3].fnum & 0xFF) | ((value & 0x07) << 8);
    }
    if (address_ >= 0xA4 && address_ <= 0xA6) {
        u32 ch = (address_ & 3);
        if (ch < 3) {
            ch_[ch].fnum = (ch_[ch].fnum & 0xFF) | ((value & 0x07) << 8);
            ch_[ch].block = (value >> 3) & 0x07;
        }
    }
    if (address_ >= 0xAC && address_ <= 0xAE) {
        u32 ch = (address_ & 3) + 3;
        if (ch < 6) {
            ch_[ch].fnum = (ch_[ch].fnum & 0xFF) | ((value & 0x07) << 8);
            ch_[ch].block = (value >> 3) & 0x07;
        }
    }
    if (address_ >= 0xB0 && address_ <= 0xB3) {
        u32 ch = address_ & 3;
        if (ch < 3) {
            ch_[ch].algorithm = value & 7;
            ch_[ch].feedback = (value >> 3) & 7;
            ch_[ch].panL = (value & 0x80) ? 1 : 0;
            ch_[ch].panR = (value & 0x40) ? 1 : 0;
        }
    }
    if (address_ >= 0xB4 && address_ <= 0xB6) {
        u32 ch = (address_ & 3) + 3;
        if (ch < 6) {
            ch_[ch].algorithm = value & 7;
            ch_[ch].feedback = (value >> 3) & 7;
            ch_[ch].panL = (value & 0x80) ? 1 : 0;
            ch_[ch].panR = (value & 0x40) ? 1 : 0;
        }
    }
    if (address_ == 0x2B) {
        // DAC mode is enabled by bit 7; channel 6 output is then taken from
        // the DAC register (0x2A) rather than FM.
    }
    if (address_ == 0x2A) {
        // DAC sample; rendered in generate().
    }
}

u8 Ym2612::read(u32 port) {
    if (port == 0) return status_ | 0x00;
    return 0;
}

int Ym2612::activeChannels() const {
    int n = 0;
    for (const auto& c : ch_) if (c.keyOn) ++n;
    return n;
}

void Ym2612::keyOn(u32 channel, bool on) {
    if (channel >= 6) return;
    Channel& c = ch_[channel];
    c.keyOn = on ? 0x0F : 0;
    for (int i = 0; i < 4; ++i) {
        Operator& op = ops_[channel * 4 + i];
        if (on) {
            op.state = 0;
            op.env = 0x7F;
            op.phase = 0;
            op.key = 1;
        } else {
            op.state = 3;
            op.key = 0;
        }
    }
}

int Ym2612::sine(s32 phase) const {
    // 256-entry quarter-wave table is enough for the current accuracy level.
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
    s32 idx = (phase >> 16) & 0xFF;
    return table[idx];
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
        if (timerBCounter_ >= (timerBPeriod_ + 1) * 16 * 16) {
            timerBCounter_ = 0;
            status_ |= 0x02;
            irq_ = true;
        }
    }
}

void Ym2612::generate(s16* outStereo, int frames) {
    for (int i = 0; i < frames; ++i) {
        s32 mixL = 0, mixR = 0;
        for (u32 c = 0; c < 6; ++c) {
            Channel& ch = ch_[c];
            if (!ch.keyOn) continue;
            s32 opsOut[4] = {0, 0, 0, 0};
            for (u32 o = 0; o < 4; ++o) {
                Operator& op = ops_[c * 4 + o];
                // Envelope approximation.
                if (op.state == 0) {
                    op.env -= std::max(1, 127 / 8);
                    if (op.env <= 0) { op.env = 0; op.state = 2; }
                } else if (op.state == 3) {
                    op.env += std::max(1, 127 / 16);
                    if (op.env > 127) op.env = 127;
                }
                // Phase increment.
                u32 inc = (ch.fnum << (ch.block + 2)) >> 2;
                op.phase += (inc * (1 + (o == 3 ? 0 : 0))) & 0xFFFFFF;
                s32 wave = sine(static_cast<s32>(op.phase));
                // Total level attenuation.
                u8 tl = reg_[0x40 + c * 4 + o] & 0x7F;
                wave = (wave * (127 - tl)) / 127;
                wave = (wave * (127 - op.env)) / 127;
                op.out = wave;
                opsOut[o] = wave;
            }
            s32 sample = 0;
            switch (ch.algorithm) {
            case 0: sample = opsOut[0] + opsOut[1] + opsOut[2] + opsOut[3]; break;
            case 1: sample = opsOut[0] + opsOut[1] + opsOut[2]; break;
            case 2: sample = opsOut[0] + (opsOut[1] * 2); break;
            case 3: sample = opsOut[0] + opsOut[1]; break;
            case 4: sample = opsOut[0] * 2; break;
            case 5: sample = opsOut[0] + opsOut[2]; break;
            case 6: sample = opsOut[0] + opsOut[1] + opsOut[2]; break;
            default: sample = opsOut[0]; break;
            }
            if (reg_[0x2B] & 0x80 && c == 5) {
                sample = static_cast<s8>(reg_[0x2A]) * 256;
                ch.panL = 1; ch.panR = 1;
            }
            sample = std::clamp(sample, -32768, 32767);
            if (ch.panL) mixL += sample;
            if (ch.panR) mixR += sample;
            op_dummy:;
        }
        mixL /= 6;
        mixR /= 6;
        outStereo[i * 2] = static_cast<s16>(std::clamp(mixL, -32768, 32767));
        outStereo[i * 2 + 1] = static_cast<s16>(std::clamp(mixR, -32768, 32767));
        tickTimers();
    }
}

void Ym2612::updateEnvelope(Operator&, u32, u32) {}
void Ym2612::updatePhase(Operator&, u32, u32) {}
s32 Ym2612::operatorOutput(u32, u32, s32) { return 0; }

} // namespace md
