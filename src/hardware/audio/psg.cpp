#include "hardware/audio/psg.h"
#include <algorithm>

namespace md {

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
    // SN76489 latch byte: 1 cc t dddd (cc = channel, t = freq/noise-control
    // when 1 and volume when 0). Data byte: 0 dddddd.
    if (value & 0x80) {
        latchedChannel_ = static_cast<u8>((value >> 5) & 3);
        isNoise_ = latchedChannel_ == 3;
        isFreq_ = (value & 0x10) != 0;
        if (isNoise_) {
            if (isFreq_) noiseControl_ = static_cast<u8>(value & 0x07);
            else noise_.volume = static_cast<u8>(value & 0x0F);
        } else {
            Tone& t = tones_[latchedChannel_];
            if (isFreq_) t.period = static_cast<u16>((t.period & 0x3F0) | (value & 0x0F));
            else t.volume = static_cast<u8>(value & 0x0F);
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
            if (t.period < 2) t.period = 2;
            t.counter += cyclesPerSample;
            if (t.counter >= t.period) {
                t.counter -= t.period;
                t.output = !t.output;
            }
            if (t.output && t.volume < 15) {
                int amp = (15 - t.volume) * 256;
                mix += amp;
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
        if ((noiseLfsr_ & 1) && noise_.volume < 15) {
            mix += (15 - noise_.volume) * 256;
        }
        mix = std::clamp(mix, -32768, 32767);
        if (gain_ != 100) mix = mix * gain_ / 100;
        outStereo[i * 2] = static_cast<s16>(mix);
        outStereo[i * 2 + 1] = static_cast<s16>(mix);
        (void)cyclesPerSample;
    }
}

} // namespace md
