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
}

void Psg::write(u8 value) {
    if (value & 0x80) {
        latchedChannel_ = static_cast<u8>((value >> 4) & 3);
        isNoise_ = (value & 0x10) != 0;
        if (latchedChannel_ == 3) {
            noiseControl_ = static_cast<u8>(value & 0x07);
        }
    }
    switch (latchedChannel_) {
    case 0: case 1: case 2:
        if (value & 0x10) {
            u16 p = static_cast<u16>((tones_[latchedChannel_].period & 0x3F0) | (value & 0x0F));
            tones_[latchedChannel_].period = p;
        } else {
            u16 p = static_cast<u16>((tones_[latchedChannel_].period & 0x00F) | ((value & 0x3F) << 4));
            tones_[latchedChannel_].period = p;
            tones_[latchedChannel_].volume = static_cast<u8>(value & 0x0F);
        }
        break;
    default:
        if (value & 0x10) noiseControl_ = static_cast<u8>(value & 0x07);
        else noise_.volume = static_cast<u8>(value & 0x0F);
        break;
    }
}

void Psg::generate(s16* outStereo, int frames) {
    const double cyclesPerSample = static_cast<double>(clock_) / (sampleRate_ * 16.0);
    for (int i = 0; i < frames; ++i) {
        s32 mix = 0;
        for (int c = 0; c < 3; ++c) {
            Tone& t = tones_[c];
            if (t.period < 2) t.period = 2;
            t.counter = static_cast<u16>(t.counter + 1);
            if (t.counter >= t.period) {
                t.counter = 0;
                t.output = !t.output;
            }
            if (t.output && t.volume < 15) {
                int amp = (15 - t.volume) * 256;
                mix += amp;
            }
        }
        // Noise channel.
        u32 period = (noiseControl_ & 3) == 3 ? 32 : (32u << (noiseControl_ & 3));
        noiseCounter_++;
        if (noiseCounter_ >= period) {
            noiseCounter_ = 0;
            u32 bit = ((noiseLfsr_ & 1) ^ ((noiseLfsr_ >> 3) & 1)) & 1;
            noiseLfsr_ = (noiseLfsr_ >> 1) | (bit << 15);
        }
        if ((noiseLfsr_ & 1) && noise_.volume < 15) {
            mix += (15 - noise_.volume) * 256;
        }
        mix = std::clamp(mix, -32768, 32767);
        outStereo[i * 2] = static_cast<s16>(mix);
        outStereo[i * 2 + 1] = static_cast<s16>(mix);
        (void)cyclesPerSample;
    }
}

} // namespace md
