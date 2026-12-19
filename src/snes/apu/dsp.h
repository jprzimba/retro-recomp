#pragma once
// S-DSP: 8-voice sample playback (BRR decode, pitch/modulation, ADSR/GAIN
// envelopes, noise, echo/FIR) at the SNES 32 kHz sample clock.
//
// The implementation processes one complete output sample per call using the
// documented register layout and volume/envelope/BRR semantics. The SnesApu
// calls sample() every 32 SPC700 CPU cycles.
#include "common/types.h"
#include <vector>

namespace RetroRecomp::snes {

class SnesDsp {
public:
    void reset();
    void writeReg(u8 address, u8 value);
    u8 readReg(u8 address) const;

    // Produces one stereo 32 kHz sample, reading/updating echo memory in ARAM.
    void sample(std::vector<u8>& aram, s16& left, s16& right);

    // Per-bus host volume controls (SNES music/effects sliders). Looping
    // (sustained) BRR voices and long samples feed the music bus; one-shot
    // BRR voices that end with End+Mute and noise voices feed the effects bus.
    // The mix (including echo sourced from those voices) is scaled before
    // master volume.
    void setBusVolumes(int musicPercent, int sfxPercent);

    u64 samplesGenerated() const { return samplesGenerated_; }
    u8 voiceEnvX(int voice) const { return envx_[voice & 7]; }
    u8 voiceOutX(int voice) const { return outx_[voice & 7]; }

private:
    enum class EnvMode : u8 { Release,
                              Attack,
                              Decay,
                              Sustain };

    struct Voice {
        bool active = false;
        u16 brrAddress = 0;
        u16 loopAddress = 0;
        int interpPos = 0; // 0..0x7FFF relative to the 12-sample ring
        s16 sampleBuffer[24]{}; // 12-sample ring, mirrored at +12
        int bufferPos = 0;
        int brrOffset = 1;
        s32 envelope = 0;
        s32 previousEnvelope = 0;
        EnvMode mode = EnvMode::Release;
        u8 header = 0;
        s16 lastOutput = 0;
        bool sfxBus = false;
    };

    void decodeChunk(int index, Voice& voice, const std::vector<u8>& aram);
    void startVoice(int index, Voice& voice, const std::vector<u8>& aram);
    void runEnvelope(int index, Voice& voice);
    bool ratePoll(u32 rate) const;
    int interpolate(const Voice& voice) const;

    u8 regs_[128]{};
    Voice voices_[8]{};
    u8 envx_[8]{};
    u8 outx_[8]{};
    u8 endx_ = 0;
    u8 konPending_ = 0;
    u8 dspResetActive_ = 0;
    u16 frameCounter_ = 0;
    u16 noiseLfsr_ = 0x4000;
    s16 echoHistory_[2][8]{};
    int echoHistoryPos_ = 0;
    int echoOffset_ = 0;
    u64 samplesGenerated_ = 0;
    double musicGain_ = 1.0;
    double sfxGain_ = 1.0;
};

} // namespace RetroRecomp::snes
