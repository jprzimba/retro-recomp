#include "megadrive/hardware/audio/psg.h"
#include <algorithm>

namespace RetroRecomp {

void Psg::init(u32 clock) {
    clock_ = clock;
    reset();
}

void Psg::reset() {
    tones_ = {};
    noise_ = {};
    noiseControl_ = 0;
    noiseLfsr_ = 0x8000;
    noiseCounter_ = 0;
    latchedChannel_ = 0;
    isNoise_ = false;
    isFreq_ = false;
    writes_ = 0;
}

void Psg::write(u8 value) {
    ++writes_;
    // SN76489 latch byte: 1 R2 R1 R0 D3 D2 D1 D0, where R2-R0 selects the
    // register: 000/010/100 = tone 1/2/3 frequency, 001/011/101 = tone
    // 1/2/3 volume, 110 = noise control, 111 = noise volume. So bit 4
    // (R0) set means VOLUME, clear means frequency/control. (Inverting
    // this turns the driver's volume-15 silence writes into inaudible
    // period writes and its frequency writes into max-volume tones --
    // a constant 7457 Hz whine at period 15, volume 0.)
    // Data byte: 0 dddddd (uses the latched register type).
    if (value & 0x80) {
        latchedChannel_ = static_cast<u8>((value >> 5) & 3);
        isNoise_ = latchedChannel_ == 3;
        isFreq_ = (value & 0x10) == 0;
        if (isNoise_) {
            if (isFreq_)
                noiseControl_ = static_cast<u8>(value & 0x07);
            else
                noise_.volume = static_cast<u8>(value & 0x0F);
        } else {
            Tone& t = tones_[latchedChannel_];
            if (isFreq_)
                t.period = static_cast<u16>((t.period & 0x3F0) | (value & 0x0F));
            else
                t.volume = static_cast<u8>(value & 0x0F);
        }
        return;
    }

    if (isNoise_) {
        if (!isFreq_) noise_.volume = static_cast<u8>(value & 0x0F);
        return;
    }
    Tone& t = tones_[latchedChannel_];
    if (isFreq_) {
        t.period = static_cast<u16>((t.period & 0x00F) | ((value & 0x3F) << 4));
    } else {
        t.volume = static_cast<u8>(value & 0x0F);
    }
}

void Psg::generate(s16* outStereo, int frames) {
    const double cyclesPerSample = static_cast<double>(clock_) / (sampleRate_ * 16.0);
    for (int i = 0; i < frames; ++i) {
        s32 mix = 0;
        for (int c = 0; c < 3; ++c) {
            Tone& t = tones_[c];
            // SN76489 tone counter is 10-bit: a register value of 0 wraps
            // like 1024 and gives the lowest tone (~109 Hz on the Mega
            // Drive clock), not the highest. Clamping 0/1 to 2 turned After
            // Burner II's period-0 PSG write into a 22 kHz near-Nyquist
            // buzz, and mutating t.period corrupted the next 10-bit
            // frequency write.
            const u32 period = t.period ? t.period : 1024u;
            t.counter += cyclesPerSample;
            if (t.counter >= period) {
                t.counter -= period;
                t.output = !t.output;
            }
            if (t.volume < 15) {
                // Bipolar output: the console AC-couples the unipolar chip
                // signal, so a 50% square wave is centred on zero here.
                // Unipolar output would add a constant DC offset (audible
                // hum/distortion) whenever a tone channel is active.
                const int amp = (15 - t.volume) * 256;
                mix += t.output ? amp : -amp;
            }
        }
        // Noise channel.
        u32 period = (noiseControl_ & 3) == 3 ? 32 : (32u << (noiseControl_ & 3));
        noiseCounter_ += cyclesPerSample;
        if (noiseCounter_ >= period) {
            noiseCounter_ -= period;
            u32 bit = ((noiseLfsr_ & 1) ^ ((noiseLfsr_ >> 3) & 1)) & 1;
            noiseLfsr_ = (noiseLfsr_ >> 1) | (bit << 15);
        }
        if (noise_.volume < 15) {
            const int amp = (15 - noise_.volume) * 256;
            mix += (noiseLfsr_ & 1) ? amp : -amp;
        }
        mix = std::clamp(mix, -32768, 32767);
        if (gain_ != 100) mix = mix * gain_ / 100;
        outStereo[i * 2] = static_cast<s16>(mix);
        outStereo[i * 2 + 1] = static_cast<s16>(mix);
        (void)cyclesPerSample;
    }
}

} // namespace RetroRecomp
