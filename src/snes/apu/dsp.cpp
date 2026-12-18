#include "snes/apu/dsp.h"
#include <algorithm>
#include <cstring>
#include <cmath>

namespace RetroRecomp::snes {

namespace {
inline s16 clamp16(int v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<s16>(v);
}

// Number of 32 kHz samples between envelope/noise rate events (from the
// documented S-DSP rate table).
constexpr u16 kCounterPeriod[32] = {
    0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128,
    96, 80, 64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1};
constexpr u16 kCounterOffset[32] = {
    0, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536,
    0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 536, 0, 1040, 0, 0};

constexpr u8 kRegMvoll = 0x0C;
constexpr u8 kRegMvolr = 0x1C;
constexpr u8 kRegEvoll = 0x2C;
constexpr u8 kRegEvolr = 0x3C;
constexpr u8 kRegKon = 0x4C;
constexpr u8 kRegKoff = 0x5C;
constexpr u8 kRegFlg = 0x6C;
constexpr u8 kRegEndx = 0x7C;
constexpr u8 kRegEfb = 0x0D;
constexpr u8 kRegPmon = 0x2D;
constexpr u8 kRegNon = 0x3D;
constexpr u8 kRegEon = 0x4D;
constexpr u8 kRegDir = 0x5D;
constexpr u8 kRegEsa = 0x6D;
constexpr u8 kRegEdl = 0x7D;
} // namespace

void SnesDsp::reset() {
    std::memset(regs_, 0, sizeof regs_);
    for (Voice& v : voices_) v = Voice{};
    std::memset(envx_, 0, sizeof envx_);
    std::memset(outx_, 0, sizeof outx_);
    std::memset(echoHistory_, 0, sizeof echoHistory_);
    endx_ = 0;
    konPending_ = 0;
    dspResetActive_ = 0;
    frameCounter_ = 0;
    noiseLfsr_ = 0x4000;
    echoHistoryPos_ = 0;
    echoOffset_ = 0;
    samplesGenerated_ = 0;
    musicGain_ = 1.0;
    sfxGain_ = 1.0;
    // FLG = $E0 at power-on: noise off, echo writes disabled, muted, reset.
    regs_[kRegFlg] = 0xE0;
}

void SnesDsp::setBusVolumes(int musicPercent, int sfxPercent) {
    musicGain_ = static_cast<double>(std::clamp(musicPercent, 0, 100)) / 100.0;
    sfxGain_ = static_cast<double>(std::clamp(sfxPercent, 0, 100)) / 100.0;
}

void SnesDsp::writeReg(u8 address, u8 value) {
    address &= 0x7F;
    if (address >= 0x80) return;
    switch (address) {
    case kRegKon:
        regs_[address] = value;
        konPending_ = static_cast<u8>(konPending_ | value);
        return;
    case kRegEndx:
        // Any write clears all ENDX flags.
        endx_ = 0;
        regs_[address] = 0;
        return;
    case kRegFlg:
        regs_[address] = value;
        dspResetActive_ = (value & 0x80) ? 1 : 0;
        if (dspResetActive_) {
            for (Voice& v : voices_) {
                v.mode = EnvMode::Release;
                v.envelope = 0;
            }
        }
        return;
    default:
        regs_[address] = value;
        return;
    }
}

u8 SnesDsp::readReg(u8 address) const {
    address &= 0x7F;
    switch (address) {
    case kRegEndx: return endx_;
    default: return regs_[address];
    }
}

bool SnesDsp::ratePoll(u32 rate) const {
    if (rate == 0 || rate >= 32) return false;
    return (static_cast<u32>(frameCounter_) + kCounterOffset[rate]) % kCounterPeriod[rate] == 0;
}

void SnesDsp::decodeBlock(Voice& voice, const std::vector<u8>& aram) {
    const u8 header = aram[voice.brrAddress & 0xFFFF];
    voice.header = header;
    const int shift = header >> 4;
    const int filter = (header >> 2) & 3;
    const u8* data = aram.data();
    int oldSample = voice.oldSample;
    int olderSample = voice.olderSample;
    for (int i = 0; i < 16; ++i) {
        const u8 byte = data[static_cast<u16>(voice.brrAddress + 1 + (i >> 1))];
        const int nibble = (i & 1) ? (byte & 0x0F) : (byte >> 4);
        int s = (nibble & 0x08) ? (nibble - 16) : nibble; // sign-extend 4-bit
        if (shift <= 12) s = (s << shift) >> 1;
        else s &= ~0x7FF;
        switch (filter) {
        case 0:
            break;
        case 1:
            s += oldSample + ((-oldSample) >> 4);
            break;
        case 2:
            s += (oldSample << 1) + ((-oldSample * 3) >> 5) - olderSample +
                 (olderSample >> 4);
            break;
        case 3:
            s += (oldSample << 1) + ((-oldSample * 13) >> 6) - olderSample +
                 ((olderSample * 3) >> 4);
            break;
        default:
            break;
        }
        // Clamp to the documented 15-bit BRR sample range.
        if (s > 0x3FFF) s = 0x3FFF;
        if (s < -0x4000) s = -0x4000;
        olderSample = oldSample;
        oldSample = s;
        voice.samples[i] = static_cast<s16>(s);
    }
    voice.oldSample = oldSample;
    voice.olderSample = olderSample;
}

void SnesDsp::advanceBlock(Voice& voice, std::vector<u8>& aram) {
    const bool loop = (voice.header & 1) != 0;
    const bool mute = (voice.header & 3) == 1;
    if (loop) {
        voice.brrAddress = voice.loopAddress;
        endx_ = static_cast<u8>(endx_ | (1u << (&voice - voices_)));
        if (mute) {
            voice.mode = EnvMode::Release;
            voice.envelope = 0;
        }
    } else {
        voice.brrAddress = static_cast<u16>(voice.brrAddress + 9);
    }
    decodeBlock(voice, aram);
}

void SnesDsp::startVoice(int index, Voice& voice, const std::vector<u8>& aram) {
    const u8 srcn = regs_[index * 0x10 + 4];
    const u16 dirAddr = static_cast<u16>((static_cast<u16>(regs_[kRegDir]) << 8) +
                                         static_cast<u16>(srcn) * 4);
    const u16 start = static_cast<u16>(aram[dirAddr & 0xFFFF] |
                                       (static_cast<u16>(aram[(dirAddr + 1) & 0xFFFF]) << 8));
    const u16 loop = static_cast<u16>(aram[(dirAddr + 2) & 0xFFFF] |
                                      (static_cast<u16>(aram[(dirAddr + 3) & 0xFFFF]) << 8));
    voice.active = true;
    voice.brrAddress = start;
    voice.loopAddress = loop;
    voice.pitchCounter = 0;
    voice.oldSample = 0;
    voice.olderSample = 0;
    voice.envelope = 0;
    voice.previousEnvelope = 0;
    voice.mode = EnvMode::Attack;
    voice.lastOutput = 0;
    voice.header = 0;
    // Classify the sample by its BRR loop/end flags: a looping sample is a
    // sustained music instrument; an End+Mute one-shot is an effect/percussion
    // voice. Unknown/long samples stay on the music bus.
    voice.sfxBus = false;
    {
        u16 scan = start;
        for (int block = 0; block < 512; ++block) {
            const u8 h = aram[scan & 0xFFFF];
            const u8 code = h & 3;
            if (code == 1) {
                voice.sfxBus = true;
                break;
            }
            if (code == 3) break;
            scan = static_cast<u16>(scan + 9);
        }
    }
    decodeBlock(voice, aram);
    // A hardware KON while the voice is already keyed off is immediately
    // overridden by the KOFF/FLG-reset state on the following sample.
    if ((regs_[kRegKoff] & (1u << index)) || (regs_[kRegFlg] & 0x80)) {
        voice.mode = EnvMode::Release;
        voice.envelope = 0;
    }
}

void SnesDsp::runEnvelope(int index, Voice& voice) {
    s32 envelope = voice.envelope;
    if (voice.mode == EnvMode::Release) {
        envelope -= 8;
        if (envelope < 0) envelope = 0;
        voice.envelope = envelope;
        return;
    }
    const u8 adsr1 = regs_[index * 0x10 + 5];
    const u8 adsr2 = regs_[index * 0x10 + 6];
    const u8 gain = regs_[index * 0x10 + 7];
    s32 rate;
    s32 envelopeData = adsr2;
    if (adsr1 & 0x80) {
        if (voice.mode >= EnvMode::Decay) {
            --envelope;
            envelope -= envelope >> 8;
            rate = envelopeData & 0x1F;
            if (voice.mode == EnvMode::Decay) {
                rate = ((adsr1 >> 4) & 7) * 2 + 16;
            }
        } else {
            rate = (adsr1 & 0x0F) * 2 + 1;
            envelope += rate < 31 ? 0x20 : 0x400;
        }
    } else {
        envelopeData = gain;
        const int mode = gain >> 5;
        if (mode < 4) {
            envelope = static_cast<s32>(gain & 0x7F) << 4;
            rate = 31;
        } else {
            rate = gain & 0x1F;
            if (mode == 4) {
                envelope -= 0x20;
            } else if (mode < 6) {
                --envelope;
                envelope -= envelope >> 8;
            } else {
                envelope += 0x20;
                if (mode > 6 && static_cast<u32>(voice.previousEnvelope) >= 0x600) {
                    envelope += 8 - 0x20;
                }
            }
        }
    }
    if ((envelope >> 8) == (envelopeData >> 5) && voice.mode == EnvMode::Decay) {
        voice.mode = EnvMode::Sustain;
    }
    voice.previousEnvelope = envelope;
    if (static_cast<u32>(envelope) > 0x7FF) {
        envelope = envelope < 0 ? 0 : 0x7FF;
        if (voice.mode == EnvMode::Attack) voice.mode = EnvMode::Decay;
    }
    if (ratePoll(static_cast<u32>(rate))) voice.envelope = envelope;
}

int SnesDsp::interpolate(const Voice& voice) const {
    const int idx = (voice.pitchCounter >> 12) & 0x0F;
    const int frac = voice.pitchCounter & 0x0FFF;
    const int cur = voice.samples[idx];
    const int next = idx < 15 ? voice.samples[idx + 1] : voice.samples[idx];
    return cur + (((next - cur) * frac) >> 12);
}

void SnesDsp::sample(std::vector<u8>& aram, s16& left, s16& right) {
    s16 mainL = 0, mainR = 0;
    s16 echoVoiceL = 0, echoVoiceR = 0;
    const u8 flg = regs_[kRegFlg];
    const u8 koff = regs_[kRegKoff];
    const u8 pmon = regs_[kRegPmon];
    const u8 non = regs_[kRegNon];
    const u8 eon = regs_[kRegEon];
    if (dspResetActive_) {
        for (Voice& v : voices_) {
            v.mode = EnvMode::Release;
            v.envelope = 0;
        }
    }
    // KOFF and FLG.7 are level states applied before the KON latch.
    for (int i = 0; i < 8; ++i) {
        if (koff & (1u << i)) voices_[i].mode = EnvMode::Release;
    }
    for (int i = 0; i < 8; ++i) {
        if (konPending_ & (1u << i)) {
            startVoice(i, voices_[i], aram);
        }
    }
    konPending_ = 0;

    // Shared noise LFSR.
    if (ratePoll(flg & 0x1F)) {
        const u16 feedback = static_cast<u16>((noiseLfsr_ << 13) ^ (noiseLfsr_ << 14));
        noiseLfsr_ = static_cast<u16>((feedback & 0x4000) | (noiseLfsr_ >> 1));
    }
    const s16 noiseOut = static_cast<s16>(noiseLfsr_ << 1);

    for (int i = 0; i < 8; ++i) {
        Voice& v = voices_[i];
        if (!v.active) {
            envx_[i] = 0;
            outx_[i] = 0;
            v.lastOutput = 0;
            continue;
        }
        // Pitch modulation uses the previous voice's envelope-scaled output.
        int pitch = regs_[i * 0x10 + 2] | ((regs_[i * 0x10 + 3] & 0x3F) << 8);
        if (i > 0 && (pmon & (1u << i))) {
            const int factor = (static_cast<int>(voices_[i - 1].lastOutput) >> 4) + 0x400;
            pitch = (pitch * factor) >> 10;
        }
        int current = interpolate(v);
        if (non & (1u << i)) current = noiseOut;
        int out = (current * v.envelope) >> 11;
        out &= ~1;
        v.lastOutput = static_cast<s16>(out);
        outx_[i] = static_cast<u8>(out >> 8);
        envx_[i] = static_cast<u8>(v.envelope >> 4);
        regs_[i * 0x10 + 8] = envx_[i];
        regs_[i * 0x10 + 9] = outx_[i];

        const s8 volL = static_cast<s8>(regs_[i * 0x10 + 0]);
        const s8 volR = static_cast<s8>(regs_[i * 0x10 + 1]);
        const double busGain = (v.sfxBus || (non & (1u << i))) ? sfxGain_ : musicGain_;
        const int baseL = (out * volL) >> 7;
        const int baseR = (out * volR) >> 7;
        const int ampL = static_cast<int>(std::lround(baseL * busGain));
        const int ampR = static_cast<int>(std::lround(baseR * busGain));
        mainL = clamp16(mainL + ampL);
        mainR = clamp16(mainR + ampR);
        if (eon & (1u << i)) {
            echoVoiceL = clamp16(echoVoiceL + ampL);
            echoVoiceR = clamp16(echoVoiceR + ampR);
        }

        // Advance the BRR pitch counter and envelope for the next sample.
        if (v.pitchCounter + pitch >= 0x10000) {
            const u32 total = static_cast<u32>(v.pitchCounter) + static_cast<u32>(pitch);
            const int blocks = total >> 16;
            v.pitchCounter = static_cast<u16>(total & 0xFFFF);
            for (int b = 0; b < blocks; ++b) advanceBlock(v, aram);
        } else {
            v.pitchCounter = static_cast<u16>(v.pitchCounter + pitch);
        }
        runEnvelope(i, v);
    }

    // Advance the shared rate counter once per output sample.
    if (frameCounter_ == 0) frameCounter_ = 0x7800;
    --frameCounter_;

    // Echo: read the delayed buffer entry, run the 8-tap FIR, add feedback
    // into the echo RAM write, and mix the filtered echo into the output.
    const u16 esa = static_cast<u16>(regs_[kRegEsa]) << 8;
    const u16 echoAddress = static_cast<u16>(esa + static_cast<u16>(echoOffset_));
    const s16 readL = static_cast<s16>(aram[echoAddress & 0xFFFF] |
                                       (static_cast<u16>(aram[(echoAddress + 1) & 0xFFFF]) << 8));
    const s16 readR = static_cast<s16>(aram[(echoAddress + 2) & 0xFFFF] |
                                       (static_cast<u16>(aram[(echoAddress + 3) & 0xFFFF]) << 8));
    echoHistoryPos_ = (echoHistoryPos_ + 1) & 7;
    echoHistory_[0][echoHistoryPos_] = static_cast<s16>(readL >> 1);
    echoHistory_[1][echoHistoryPos_] = static_cast<s16>(readR >> 1);
    int sumL = 0, sumR = 0;
    for (int k = 0; k < 8; ++k) {
        const s8 fir = static_cast<s8>(regs_[0x0F + k * 0x10]);
        const int idx = (echoHistoryPos_ + 1 + k) & 7;
        sumL += (static_cast<int>(echoHistory_[0][idx]) * fir) >> 6;
        sumR += (static_cast<int>(echoHistory_[1][idx]) * fir) >> 6;
    }
    const s16 firL = clamp16(sumL);
    const s16 firR = clamp16(sumR);
    const s8 mvolL = static_cast<s8>(regs_[kRegMvoll]);
    const s8 mvolR = static_cast<s8>(regs_[kRegMvolr]);
    const s8 evolL = static_cast<s8>(regs_[kRegEvoll]);
    const s8 evolR = static_cast<s8>(regs_[kRegEvolr]);
    const s8 efb = static_cast<s8>(regs_[kRegEfb]);
    const int mainOutL = (static_cast<int>(mainL) * mvolL) >> 7;
    const int mainOutR = (static_cast<int>(mainR) * mvolR) >> 7;
    const int echoOutL = (static_cast<int>(firL) * evolL) >> 7;
    const int echoOutR = (static_cast<int>(firR) * evolR) >> 7;
    int outL = clamp16(mainOutL + echoOutL);
    int outR = clamp16(mainOutR + echoOutR);
    if (flg & 0x40) {
        outL = 0;
        outR = 0;
    }
    s16 writeL = static_cast<s16>(clamp16(echoVoiceL + ((static_cast<int>(firL) * efb) >> 7)) & ~1);
    s16 writeR = static_cast<s16>(clamp16(echoVoiceR + ((static_cast<int>(firR) * efb) >> 7)) & ~1);
    if (!(flg & 0x20)) {
        aram[echoAddress & 0xFFFF] = static_cast<u8>(writeL & 0xFF);
        aram[(echoAddress + 1) & 0xFFFF] = static_cast<u8>(static_cast<u16>(writeL) >> 8);
        aram[(echoAddress + 2) & 0xFFFF] = static_cast<u8>(writeR & 0xFF);
        aram[(echoAddress + 3) & 0xFFFF] = static_cast<u8>(static_cast<u16>(writeR) >> 8);
    }
    const int echoLength = (regs_[kRegEdl] & 0x0F) << 11;
    echoOffset_ += 4;
    if (echoLength <= 0 || echoOffset_ >= echoLength) echoOffset_ = 0;

    regs_[kRegEndx] = endx_;
    left = static_cast<s16>(outL);
    right = static_cast<s16>(outR);
    ++samplesGenerated_;
}

} // namespace RetroRecomp::snes
