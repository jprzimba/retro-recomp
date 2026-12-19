#include "megadrive/hardware/audio/ym2612.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace RetroRecomp {

namespace {
// YM2612 operator multiply factors (0 means 0.5).
constexpr float kMul[16] = {
    0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f,
    8.0f, 9.0f, 10.0f, 10.0f, 12.0f, 12.0f, 15.0f, 15.0f
};

// DT1 detune table from MAME/ymfm (10.10 phase-increment scale), indexed
// [FD][keycode]. FD 0-3 are the four detune depths; the DT1 sign bit selects
// the negated copy (MAME stores rows 4-7 as -rows 0-3). This is real hardware
// data, not a calibrated curve, so the detune intervals match the chip.
constexpr u8 kDtTable[4 * 32] = {
    // FD = 0
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    // FD = 1
    0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2,
    2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 8, 8,
    // FD = 2
    1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5,
    5, 6, 6, 7, 8, 8, 9, 10, 11, 12, 13, 14, 16, 16, 16, 16,
    // FD = 3
    2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7,
    8, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 20, 22, 22, 22, 22
};

// fnum top four bits -> keycode low two bits (MAME opn_fktable).
constexpr u8 kFkTable[16] = { 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 3, 3, 3, 3, 3, 3 };

// Hardware envelope-generator tables, transcribed from Genesis Plus GX /
// MAME (verified against the discrete YM2612). The envelope counter advances
// at the chip's internal EG sub-rate (clock/144/3), not at the output rate.
// `kEgInc` is the attenuation increment for one EG tick; `kEgRateSelect` and
// `kEgRateShift` map an effective rate (register rate + key-scale) to an
// increment row and a tick divider. The previous linear model made a slow
// decay (DR=4) saturate in a handful of samples instead of seconds, which
// collapsed the bass voice to its sustain level almost immediately.
constexpr u8 kEgInc[19 * 8] = {
    0, 1, 0, 1, 0, 1, 0, 1, // rates 00..11 0
    0, 1, 0, 1, 1, 1, 0, 1, // rates 00..11 1
    0, 1, 1, 1, 0, 1, 1, 1, // rates 00..11 2
    0, 1, 1, 1, 1, 1, 1, 1, // rates 00..11 3
    1, 1, 1, 1, 1, 1, 1, 1, // rate 12 0
    1, 1, 1, 2, 1, 1, 1, 2, // rate 12 1
    1, 2, 1, 2, 1, 2, 1, 2, // rate 12 2
    1, 2, 2, 2, 1, 2, 2, 2, // rate 12 3
    2, 2, 2, 2, 2, 2, 2, 2, // rate 13 0
    2, 2, 2, 4, 2, 2, 2, 4, // rate 13 1
    2, 4, 2, 4, 2, 4, 2, 4, // rate 13 2
    2, 4, 4, 4, 2, 4, 4, 4, // rate 13 3
    4, 4, 4, 4, 4, 4, 4, 4, // rate 14 0
    4, 4, 4, 8, 4, 4, 4, 8, // rate 14 1
    4, 8, 4, 8, 4, 8, 4, 8, // rate 14 2
    4, 8, 8, 8, 4, 8, 8, 8, // rate 14 3
    8, 8, 8, 8, 8, 8, 8, 8, // rate 15 0
    16, 16, 16, 16, 16, 16, 16, 16, // attack rates 15 2/15 3
    0, 0, 0, 0, 0, 0, 0, 0, // infinite rates
};

constexpr u8 kEgRateSelect[128] = {
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    144,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    0,
    8,
    16,
    24,
    32,
    40,
    48,
    56,
    64,
    72,
    80,
    88,
    96,
    104,
    112,
    120,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
    128,
};

constexpr u8 kEgRateShift[128] = {
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    11,
    10,
    10,
    10,
    10,
    9,
    9,
    9,
    9,
    8,
    8,
    8,
    8,
    7,
    7,
    7,
    7,
    6,
    6,
    6,
    6,
    5,
    5,
    5,
    5,
    4,
    4,
    4,
    4,
    3,
    3,
    3,
    3,
    2,
    2,
    2,
    2,
    1,
    1,
    1,
    1,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
};

// Register rate field to internal rate. Note that a zero field disables the
// envelope phase (rate 0 is infinite); attack/decay/sustain use 32 + 2*field,
// release uses 34 + 4*field.
inline int egRateValue(int field) { return field ? 32 + (field << 1) : 0; }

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
// Operator order is the topology order O1..O4 (registers +0, +8, +4, +12).
// 0: 1->2->3->4   1: (1+2)->3->4   2: (1+(2->3))->4   3: ((1->2)+3)->4
// 4: (1->2)+(3->4)   5: 1->2,3,4   6: (1->2)+3+4   7: 1+2+3+4
// Verified against ymfm's s_algorithm_ops and Genesis Plus GX setup_connection.
constexpr u8 kMod1[8] = { 0x2, 0x4, 0x8, 0x2, 0x2, 0xE, 0x2, 0x0 };
constexpr u8 kMod2[8] = { 0x4, 0x4, 0x4, 0x8, 0x0, 0x0, 0x0, 0x0 };
// Algorithm 4 is (O1->O2)+(O3->O4) with carriers O2+O4; O3 modulates O4 and is
// not itself a carrier. The previous table routed O3 into O4 but also summed it
// as a carrier, which added a spurious third carrier. Algorithm 6 is
// (O1->O2)+O3+O4: O1 modulates only O2, so its extra O1->O3 path was wrong.
constexpr u8 kMod3[8] = { 0x8, 0x8, 0x8, 0x8, 0x8, 0x0, 0x0, 0x0 };
constexpr u8 kCarry1[8] = { 0, 0, 0, 0, 0, 0, 0, 1 };
constexpr u8 kCarry2[8] = { 0, 0, 0, 0, 1, 1, 1, 1 };
constexpr u8 kCarry3[8] = { 0, 0, 0, 0, 0, 1, 1, 1 };
// Modulation depth. On the chip a full-scale modulator (TL 0, no envelope)
// advances the carrier phase by ~4 sine cycles. In the 24-bit phase units used
// here (one cycle = 2^24) and a 14-bit operator output (+/-8191) that is
// kModScale = 2^24 / 2048 = 8192, matching MAME's `pm / 2048` relation. The
// previous 6144 was calibrated while the pitch was still an octave high: the
// compressed note spacing made up for the missing sideband spread, so the mix
// looked balanced but every voice had a weak harmonic series. With the correct
// octave 6144 left the spectrum mid-heavy (bass and 4-8 kHz several dB low).
constexpr s32 kModScale = 8192;

// Soft-knee limiter: keeps loud passages below full scale instead of hard
// clipping (which is audible as "estouro" on dense FM chords).
inline s16 softLimit(s32 x) {
    constexpr s32 knee = 20000;
    if (x > knee)
        x = knee + (x - knee) / 3;
    else if (x < -knee)
        x = -knee + (x + knee) / 3;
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
    dacDc_ = 128.0;
    dacWrites_ = 0;
    writes_ = 0;
    keyOnWrites_ = 0;
    keyOnChannel_.fill(0);
    ch_ = {};
    ops_ = {};
    status_ = 0;
    timerACounter_ = timerBCounter_ = 0;
    timerAPeriod_ = timerBPeriod_ = 0;
    timerAReload_ = 1024;
    timerBReload_ = 256 * 16;
    timerMode_ = 0;
    timerALoad_ = timerBLoad_ = false;
    timerAIrq_ = timerBIrq_ = false;
    irq_ = false;
    sampleCounter_ = 0;
    egCounter_ = 0;
    egAccum_ = 0.0;
    timerAccum_ = 0.0;
    phaseDiv_ = 1;
    hqRingL_.fill(0);
    hqRingR_.fill(0);
    hqPos_ = 0;
}

// Designs the anti-alias decimation filter for the current output rate: a
// windowed-sinc low-pass at ~0.42 * sampleRate (18.5 kHz at 44.1 kHz), which is
// just below the output Nyquist so folded harmonics are removed while the
// audible top octave is preserved. Kaiser window, beta 8 (~70 dB stopband).
void Ym2612::prepareHqFilter() {
    hqRate_ = sampleRate_;
    const double fs2 = 2.0 * static_cast<double>(sampleRate_ ? sampleRate_ : 48000);
    const double cutoff = 0.42 * static_cast<double>(sampleRate_ ? sampleRate_ : 48000);
    const double fc = cutoff / fs2; // cycles per 2x-rate sample
    const int m = kHqTaps - 1;
    const double beta = 8.0;
    auto besselI0 = [](double x) {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 32; ++k) {
            term *= (x * x / 4.0) / (static_cast<double>(k) * k);
            sum += term;
        }
        return sum;
    };
    const double denom = besselI0(beta);
    double sum = 0.0;
    for (int n = 0; n <= m; ++n) {
        const double x = static_cast<double>(n) - m / 2.0;
        const double sinc = (std::abs(x) < 1e-9) ? 2.0 * fc : std::sin(2.0 * 3.14159265358979323846 * fc * x) / (3.14159265358979323846 * x);
        const double r = 2.0 * static_cast<double>(n) / m - 1.0;
        const double window = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / denom;
        hqCoeffs_[static_cast<size_t>(n)] = sinc * window;
        sum += hqCoeffs_[static_cast<size_t>(n)];
    }
    for (double& c : hqCoeffs_) c /= sum; // unity gain at DC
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
        timerAReload_ = static_cast<s32>(1024u - timerAPeriod_);
        break;
    case 0x25:
        timerAPeriod_ = (timerAPeriod_ & 0x3FC) | (value & 0x03);
        timerAReload_ = static_cast<s32>(1024u - timerAPeriod_);
        break;
    case 0x26:
        timerBPeriod_ = value;
        timerBReload_ = static_cast<s32>((256u - timerBPeriod_) << 4);
        break;
    case 0x27: {
        if (std::getenv("MD_TIMER_TRACE")) {
            std::printf("TIMER27 t=%.2fs val=%02X TAper=%u TBper=%u status=%02X\n",
                        (double)genSamples_ / (double)(sampleRate_ ? sampleRate_ : 48000),
                        value, timerAPeriod_, timerBPeriod_, status_);
            std::fflush(stdout);
        }
        // b0/b1 load timers A/B, b2/b3 enable their status/IRQ flag, b4/b5
        // reset the flags. The counters only reload when a load bit goes from
        // 0 to 1, exactly like the chip.
        const u8 prevMode = timerMode_;
        // The reset bits (4/5) clear the matching overflow flag and then
        // self-clear, exactly like the chip; keep only the mode/enable/load
        // bits in the stored mode so later load-bit comparisons use them.
        timerMode_ = static_cast<u8>(value & ~0x30u);
        timerALoad_ = (value & 0x01) != 0;
        timerBLoad_ = (value & 0x02) != 0;
        timerAIrq_ = (value & 0x04) != 0;
        timerBIrq_ = (value & 0x08) != 0;
        if ((value & 0x01) && !(prevMode & 0x01)) timerACounter_ = timerAReload_;
        if ((value & 0x02) && !(prevMode & 0x02)) timerBCounter_ = timerBReload_;
        if (value & 0x10) status_ &= static_cast<u8>(~0x01);
        if (value & 0x20) status_ &= static_cast<u8>(~0x02);
        // The IRQ line follows the enabled status flags.
        if ((status_ & 0x03) == 0) irq_ = false;
        break;
    }
    case 0x28: {
        // Key-on/off: bits 7-4 select the operators (S1..S4) and bits 2-0 the
        // channel. The channel field is not linear: 0,1,2 are channels 1-3 and
        // 4,5,6 are channels 4-6 (3 and 7 are unused). Treating it linearly
        // shifts every upper channel by one and drops channel 6 entirely.
        const u32 code = value & 0x07;
        u32 channel;
        if (code < 3)
            channel = code;
        else if (code >= 4 && code <= 6)
            channel = code - 1;
        else
            break;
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
    // DT1/MUL registers ($30-$3F) also affect the phase increment, so a write
    // must refresh the per-operator detune.
    int channel = -1;
    if (addr >= 0x30 && addr <= 0x3F)
        channel = static_cast<int>(bank) * 3 + (addr & 0x03);
    else if (addr >= 0xA0 && addr <= 0xA2)
        channel = static_cast<int>(bank) * 3 + (addr - 0xA0);
    else if (addr >= 0xA4 && addr <= 0xA6)
        channel = static_cast<int>(bank) * 3 + (addr - 0xA4);
    else if (addr >= 0xB0 && addr <= 0xB2)
        channel = static_cast<int>(bank) * 3 + (addr - 0xB0);
    else if (addr >= 0xB4 && addr <= 0xB6)
        channel = static_cast<int>(bank) * 3 + (addr - 0xB4);
    if (channel >= 0) updateChannel(static_cast<u32>(channel));
}

u8 Ym2612::read(u32) {
    // Reading the status register does NOT clear the timer overflow flags on
    // hardware: they are latched until the driver writes the matching reset
    // bit in register $27 (which then self-clears). Drivers like Ambition of
    // Caesar poll the flag after disabling/restarting the timer and rely on
    // it staying latched; clearing on read stalls their sequencer.
    return status_;
}

int Ym2612::activeChannels() const {
    int n = 0;
    for (const auto& c : ch_)
        if (c.keyOn) ++n;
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
    // Keycode selects the DT1 table row (block in the high bits, fnum
    // fraction in the low bits), exactly as the chip derives it.
    c.kcode = static_cast<u8>((c.block << 2) | kFkTable[c.fnum >> 7]);
    const double clock = static_cast<double>(clock_);
    // Operator phase increment. The YM2612 datasheet relation is
    //   fnum = (144 * fnote * 2^20 / M) / 2^(block-1)
    // i.e. fnote = fnum * M / (144 * 2^(21-block)). Using 2^(20-block) here
    // played every voice exactly one octave too high, which shifted the whole
    // soundtrack up and emptied the sub-bass/bass bands relative to the
    // hardware. MAME's fn_table derivation ("increment = fnum * 2^(block-1)")
    // gives the same 2^(21-block) denominator.
    const double freq = static_cast<double>(c.fnum) * clock /
        (144.0 * std::pow(2.0, 21.0 - static_cast<double>(c.block)));
    c.baseInc = static_cast<u32>(std::max(0.0, freq) * 16777216.0 /
                                 static_cast<double>(sampleRate_ ? sampleRate_ : 48000));

    // Per-operator DT1 detune. The chip computes the phase increment as
    //   inc = (fn_table(fnum, block) + DT1[dt][keycode]) * mul
    // so the detune is an absolute frequency offset added before the
    // multiplier. One DT unit is clock/(144*2^20) Hz; in 24-bit phase units
    // per output sample that is dt * clock / (9 * sampleRate).
    const double detuneUnit = clock /
        (9.0 * static_cast<double>(sampleRate_ ? sampleRate_ : 48000));
    for (u32 o = 0; o < 4; ++o) {
        Operator& op = ops_[opIndex(channel, o)];
        const u8 dt1 = static_cast<u8>((opReg(channel, o, 0x30) >> 4) & 0x07);
        if (dt1 == 0) {
            op.detune = 0.0;
            continue;
        }
        const double sign = (dt1 & 0x04) ? -1.0 : 1.0;
        const u8 depth = static_cast<u8>(kDtTable[(dt1 & 0x03) * 32 + c.kcode]);
        op.detune = sign * static_cast<double>(depth) * detuneUnit;
    }
}

void Ym2612::keyOn(u32 channel, u8 opMask) {
    if (channel >= 6) return;
    Channel& c = ch_[channel];
    c.keyOn = opMask;
    if (opMask != 0) {
        c.fbPrev[0] = c.fbPrev[1] = 0;
        ++keyOnChannel_[channel];
    }
    for (u32 o = 0; o < 4; ++o) {
        Operator& op = ops_[opIndex(channel, o)];
        if (opMask & (1u << o)) {
            // Hardware key-on: restart the phase generator and pick the
            // starting envelope phase. A maximal attack (ar + ksr >= 94) snaps
            // the attenuation to zero and skips the attack phase entirely;
            // otherwise a still-sounding operator continues from its current
            // attenuation instead of restarting at silence.
            if (!op.key) {
                op.phase = 0;
                op.out = 0;
                const u8 arReg = opReg(channel, o, 0x50);
                const int ar = egRateValue(arReg & 0x1F);
                const int ksr = c.kcode >> (3 - ((arReg >> 6) & 3));
                const int slReg = (opReg(channel, o, 0x80) >> 4) & 0x0F;
                const int sl = (slReg == 15) ? 992 : slReg * 32;
                if (ar + ksr < 94) {
                    op.state = (op.env <= 0) ? ((sl == 0) ? 2 : 3) : 4;
                } else {
                    op.env = 0;
                    op.state = (sl == 0) ? 2 : 3;
                }
            }
            op.key = 1;
        } else {
            // Key-off: enter release if the operator is still sounding. The
            // attenuation level is retained so the release ramps from it.
            if (op.key && op.state > 1) op.state = 1;
            op.key = 0;
        }
    }
}

s32 Ym2612::renderOperator(u32 channel, u32 opIndexValue, s32 phaseMod) {
    Operator& op = ops_[opIndex(channel, opIndexValue)];
    if (op.state == 0) return 0;
    const int mul = opReg(channel, opIndexValue, 0x30) & 0x0F;
    // Apply DT1 detune before the multiplier (the chip adds it to the base
    // phase increment). Clamp at zero: a negative detune on a zero-frequency
    // note must not run the phase backwards.
    const double inc = (static_cast<double>(ch_[channel].baseInc) + op.detune) *
        static_cast<double>(kMul[mul]);
    op.phase += static_cast<u32>(std::max(0.0, inc) / phaseDiv_);
    const int tl = opReg(channel, opIndexValue, 0x40) & 0x7F;
    // Total attenuation: envelope (1/1024 of 96 dB) plus total level
    // (0.75 dB per step = 8 envelope units).
    int att = op.env + tl * 8;
    if (att > 1023) att = 1023;
    const s32 phase = static_cast<s32>(op.phase) + phaseMod;
    const s32 sine14 = sine(phase) >> 2; // ~14-bit operator
    const s32 wave = (sine14 * attToGain(att)) >> 15; // exponential output
    op.out = wave;
    return wave;
}

void Ym2612::advanceEgTick() {
    // The EG counter is shared by all channels and counts EG sub-rate ticks.
    // It is 12-bit and skips zero, exactly like the chip.
    ++egCounter_;
    if (egCounter_ == 4096) egCounter_ = 1;
    for (u32 c = 0; c < 6; ++c) {
        for (u32 o = 0; o < 4; ++o) {
            Operator& op = ops_[opIndex(c, o)];
            if (op.state != 0) advanceOperatorEg(c, o, op);
        }
    }
}

void Ym2612::advanceOperatorEg(u32 channel, u32 opIndexValue, Operator& op) {
    const u8 arReg = opReg(channel, opIndexValue, 0x50);
    const int ksr = ch_[channel].kcode >> (3 - ((arReg >> 6) & 3));
    const u8 slrr = opReg(channel, opIndexValue, 0x80);
    const int slReg = (slrr >> 4) & 0x0F;
    const int sl = (slReg == 15) ? 992 : slReg * 32;

    // Fetch the rate row and tick divider for a computed phase rate. The attack
    // rate is special: at ar + ksr >= 94 the chip blocks the attack (the
    // increment row is the all-zero "infinite" row) rather than iterating.
    auto rateFor = [&](int rate, int& shift, int& sel, bool attack) {
        const int idx = rate + ksr;
        if (attack && idx >= 94) {
            shift = 0;
            sel = 18 * 8;
        } else {
            const int clamped = idx < 128 ? idx : 127;
            shift = kEgRateShift[clamped];
            sel = kEgRateSelect[clamped];
        }
    };

    switch (op.state) {
    case 4: { // attack: exponential approach to zero attenuation
        int shift = 0, sel = 0;
        rateFor(egRateValue(arReg & 0x1F), shift, sel, true);
        if (!(egCounter_ & ((1u << shift) - 1))) {
            const int inc = kEgInc[sel + ((egCounter_ >> shift) & 7)];
            op.env += (~op.env * inc) >> 4;
            if (op.env <= 0) {
                op.env = 0;
                op.state = (sl == 0) ? 2 : 3;
            }
        }
        break;
    }
    case 3: { // decay to sustain level
        int shift = 0, sel = 0;
        rateFor(egRateValue(opReg(channel, opIndexValue, 0x60) & 0x1F), shift, sel, false);
        if (!(egCounter_ & ((1u << shift) - 1))) {
            op.env += kEgInc[sel + ((egCounter_ >> shift) & 7)];
            if (op.env >= sl) op.state = 2;
        }
        break;
    }
    case 2: { // sustain: continue decaying at the secondary rate
        int shift = 0, sel = 0;
        rateFor(egRateValue(opReg(channel, opIndexValue, 0x70) & 0x1F), shift, sel, false);
        if (!(egCounter_ & ((1u << shift) - 1))) {
            op.env += kEgInc[sel + ((egCounter_ >> shift) & 7)];
            if (op.env >= 1023) op.env = 1023;
        }
        break;
    }
    case 1: { // release
        int shift = 0, sel = 0;
        rateFor(34 + ((slrr & 0x0F) << 2), shift, sel, false);
        if (!(egCounter_ & ((1u << shift) - 1))) {
            op.env += kEgInc[sel + ((egCounter_ >> shift) & 7)];
            if (op.env >= 1023) {
                op.env = 1023;
                op.state = 0;
            }
        }
        break;
    }
    default:
        break;
    }
}

void Ym2612::tickTimers() {
    // One call == one chip sample (clock/144, ~53.27 kHz). Timing must not be
    // derived from the output sample rate, otherwise timer-driven music and
    // "wait for timer" loops run at the wrong speed.
    if (timerALoad_) {
        if (timerACounter_ > 0) --timerACounter_;
        if (timerACounter_ <= 0) {
            if (timerAIrq_) {
                status_ |= 0x01;
                irq_ = true;
            }
            timerACounter_ = timerAReload_;
        }
    }
    if (timerBLoad_) {
        timerBCounter_ -= 1;
        if (timerBCounter_ <= 0) {
            if (timerBIrq_) {
                status_ |= 0x02;
                irq_ = true;
            }
            do {
                timerBCounter_ += timerBReload_;
            } while (timerBCounter_ <= 0);
        }
    }
}

void Ym2612::generate(s16* outStereo, int frames) {
    genSamples_ += static_cast<unsigned long long>(frames);
    static const bool noDac = std::getenv("MD_NO_DAC") != nullptr;
    static const int soloChannel = [] {
        const char* e = std::getenv("MD_YM_SOLO");
        return e ? std::atoi(e) : -1;
    }();
    const u32 dacWrites = dacCount_;
    // The envelope generator runs at the chip's internal sub-rate
    // (clock/144/3), independent of the output sample rate. Accumulate the
    // fractional number of EG ticks owed per output sample.
    const double egStep = (static_cast<double>(clock_) / 432.0) /
        static_cast<double>(sampleRate_ ? sampleRate_ : 48000);
    const double chipStep = (static_cast<double>(clock_) / 144.0) /
        static_cast<double>(sampleRate_ ? sampleRate_ : 48000);
    auto dacAt = [&](int index) -> u8 {
        if (dacWrites == 0) return dacLast_;
        u32 idx = static_cast<u32>((static_cast<u64>(static_cast<u32>(index)) * dacWrites) /
                                   static_cast<u32>(frames));
        if (idx >= dacWrites) idx = dacWrites - 1;
        return dacFifo_[idx];
    };
    // AC coupling: the console blocks DC ahead of the DAC mixer, so a
    // held last sample (driver stopped streaming) must decay to silence
    // instead of sitting at a constant offset (audible hum/distortion).
    // One-pole high-pass at ~10 Hz tracks the DAC level in dacDc_.
    const double dacHpAlpha = 1.0 - std::exp(-2.0 * 3.141592653589793 * 10.0 / static_cast<double>(sampleRate_ ? sampleRate_ : 48000));
    const int subSamples = highQuality_ ? 2 : 1;
    phaseDiv_ = static_cast<u32>(subSamples);
    for (int i = 0; i < frames; ++i) {
        egAccum_ += egStep;
        while (egAccum_ >= 1.0) {
            egAccum_ -= 1.0;
            advanceEgTick();
        }
        timerAccum_ += chipStep;
        while (timerAccum_ >= 1.0) {
            timerAccum_ -= 1.0;
            tickTimers();
        }
        const double dacRaw = static_cast<double>(dacAt(i));
        dacDc_ += (dacRaw - dacDc_) * dacHpAlpha;
        const s32 dacNow = static_cast<s32>((dacRaw - dacDc_) * 64.0) * sfxGain_ / 100;
        s32 subL[2] = { 0, 0 };
        s32 subR[2] = { 0, 0 };
        for (int sub = 0; sub < subSamples; ++sub) {
            s32 mixL = 0, mixR = 0;
            for (u32 c = 0; c < 6; ++c) {
                // Diagnostic: MD_YM_SOLO=0..5 renders a single FM channel in
                // isolation so its patch/level can be compared with the reference.
                if (soloChannel >= 0 && static_cast<int>(c) != soloChannel) continue;
                Channel& ch = ch_[c];
                // Channel 6 in DAC mode outputs the DAC signal captured during this
                // line instead of the FM operators. The DAC is unsigned 8-bit with
                // 0x80 as midpoint. DAC mode follows only the $2B enable bit: the
                // Sonic 1 driver streams the SEGA voice sample with no CH6 key-on
                // and no pan bits written ($B6 stays 0), yet it is audible on
                // hardware, so neither gates the DAC; with no pan bit set the
                // DAC is centred. The output is AC-coupled (dacDc_ high-pass
                // above): a held last sample decays to silence instead of
                // sitting at a constant DC offset.
                if (c == 5 && dacEnabled() && !noDac) {
                    const s32 dac = dacNow;
                    if (sub == 0) {
                        dacEnergy_ += static_cast<unsigned long long>(dac < 0 ? -dac : dac);
                        ++dacSamples_;
                    }
                    if (ch.panL || !ch.panR) mixL += dac;
                    if (ch.panR || !ch.panL) mixR += dac;
                    continue;
                }
                bool anyActive = ch.keyOn != 0;
                if (!anyActive) {
                    for (u32 o = 0; o < 4; ++o) {
                        if (ops_[opIndex(c, o)].state != 0) {
                            anyActive = true;
                            break;
                        }
                    }
                }
                if (!anyActive) continue;

                const u32 alg = ch.algorithm & 0x07;
                s32 modIn[4] = { 0, 0, 0, 0 };
                s32 carrier = 0;

                // Operator 1 (with self-feedback) and the algorithm routing.
                // The chip shifts the sum of the two previous operator outputs right
                // by (10 - FB) and adds it directly to the 10-bit sine index (the
                // hardware does not halve feedback the way it halves modulator
                // input). One sine-index step is 1/1024 cycle = 2^24/1024 phase
                // units, so the phase offset is (prev0 + prev1) * 2^(FB + 4).
                // FB = 0 disables feedback entirely (Genesis Plus GX behaviour,
                // verified on real hardware).
                const s32 fbSum = ch.fbPrev[0] + ch.fbPrev[1];
                const s32 fbMod = ch.feedback ? (fbSum >> (10 - ch.feedback)) * 16384 : 0;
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
                if (sub == 0) {
                    channelEnergy_[c] += static_cast<unsigned long long>(carrier < 0 ? -carrier : carrier);
                    const int mag = carrier < 0 ? -carrier : carrier;
                    if (mag > channelPeak_[c]) channelPeak_[c] = mag;
                    ++channelSamples_[c];
                }
                if (ch.panL) mixL += carrier;
                if (ch.panR) mixR += carrier;
            }
            subL[sub] = mixL;
            subR[sub] = mixR;
        }
        // Sum the carriers directly. With the corrected banked register
        // mapping and exponential attenuation a dense six-channel mix already
        // reaches near full scale, so an extra make-up gain only drove the
        // soft limiter into permanent compression (measured: 1.7% of samples
        // above the knee, versus ~0% in Kega Fusion) and squashed the bass and
        // drum transients. The limiter remains as a safety net for peaks.
        s32 outL = subL[0];
        s32 outR = subR[0];
        if (subSamples == 2) {
            if (hqRate_ != sampleRate_) prepareHqFilter();
            // Push the two 2x-rate samples and run the anti-alias FIR.
            hqRingL_[hqPos_ & 63] = subL[0];
            hqRingR_[hqPos_ & 63] = subR[0];
            ++hqPos_;
            hqRingL_[hqPos_ & 63] = subL[1];
            hqRingR_[hqPos_ & 63] = subR[1];
            ++hqPos_;
            double accL = 0.0, accR = 0.0;
            for (int k = 0; k < kHqTaps; ++k) {
                const u32 idx = (hqPos_ - 1 - static_cast<u32>(k)) & 63;
                accL += hqCoeffs_[static_cast<size_t>(k)] * hqRingL_[idx];
                accR += hqCoeffs_[static_cast<size_t>(k)] * hqRingR_[idx];
            }
            outL = static_cast<s32>(std::lround(accL));
            outR = static_cast<s32>(std::lround(accR));
        }
        outStereo[i * 2] = softLimit(outL);
        outStereo[i * 2 + 1] = softLimit(outR);
    }
    if (dacWrites > 0) {
        dacLast_ = dacFifo_[dacWrites - 1];
        dacCount_ = 0;
    }
}

int Ym2612::sine(s32 phase) const {
    // The YM2612's sine table has 1024 entries whose samples sit at odd
    // half-steps, sin((2i+1)*pi/1024) (Genesis Plus GX, checked against the real
    // chip). The previous 256-entry nearest-neighbour table quantised the
    // waveform so coarsely that its images showed up as extra high/air-band
    // energy. Store the amplitude directly and interpolate the 14-bit phase
    // fraction between neighbours; one cycle is 2^24 phase units.
    static const std::array<s16, 1024> table = [] {
        std::array<s16, 1024> t{};
        for (int i = 0; i < 1024; ++i) {
            t[i] = static_cast<s16>(std::lround(
                32767.0 * std::sin((2.0 * i + 1.0) * 3.14159265358979323846 / 1024.0)));
        }
        return t;
    }();
    const u32 p = static_cast<u32>(phase);
    const u32 idx = (p >> 14) & 0x3FF;
    const u32 frac = p & 0x3FFF;
    const s32 a = table[idx];
    const s32 b = table[(idx + 1) & 0x3FF];
    return a + static_cast<s32>((static_cast<s64>(b - a) * frac) >> 14);
}

} // namespace RetroRecomp
