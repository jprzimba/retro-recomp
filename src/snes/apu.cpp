#include "snes/apu.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace RetroRecomp::snes {

SnesApu::SnesApu() { reset(); }

void SnesApu::reset() {
    aram_.assign(0x10000, 0);
    for (int i = 0; i < 4; ++i) {
        hostPort_[i] = 0;
        apuPort_[i] = 0;
        portWriteSeq_[i] = 0;
    }
    transferConsumedSeq0_ = 0;
    transferConsumedSeq1_ = 0;
    dspAddr_ = 0xFF;
    control_ = 0xB0;
    testReg_ = 0x0A;
    aux4_ = aux5_ = 0xFF;
    for (Timer& timer : timers_) timer = Timer{};
    for (int i = 0; i < 3; ++i) timers_[i].target = 0xFF;
    cycleBudget_ = 0;
    dspCycleCounter_ = 0;
    dsp_.reset();
    dsp_.setBusVolumes(musicVolume_, sfxVolume_);
    spc_.reset(this);
    iplState_ = IplState::Inactive;
    iplActive_ = false;
    iplDone_ = false;
    entryPoint_ = 0;
    bytesUploaded_ = 0;
    iplClearIndex_ = 0xEF;
    transferAddr_ = 0;
    transferY_ = 0;
    resetResampler();
    bassL_.reset();
    bassR_.reset();
    if (bassBoost_) configureBass();
    outBufferFrames_ = 0;
    audioFrames_ = 0;
    droppedAudioFrames_ = 0;
    nonZeroAudioFrames_ = 0;
    audioPeak_ = 0;
    audioSumSquares_ = 0.0;
}

u8 SnesApu::readPort(int index) const { return apuPort_[index & 3]; }

void SnesApu::writePort(int index, u8 value) {
    const int port = index & 3;
    hostPort_[port] = value;
    ++portWriteSeq_[port];
}

double SnesApu::audioRms() const {
    if (audioFrames_ == 0) return 0.0;
    return std::sqrt(audioSumSquares_ / static_cast<double>(audioFrames_ * 2));
}

void SnesApu::setMusicVolume(int percent) {
    musicVolume_ = std::clamp(percent, 0, 100);
    dsp_.setBusVolumes(musicVolume_, sfxVolume_);
}

void SnesApu::setSfxVolume(int percent) {
    sfxVolume_ = std::clamp(percent, 0, 100);
    dsp_.setBusVolumes(musicVolume_, sfxVolume_);
}

void SnesApu::setHighQualityAudio(bool enabled) {
    if (highQualityAudio_ == enabled) return;
    highQualityAudio_ = enabled;
    resetResampler();
}

void SnesApu::setBassBoost(bool enabled) {
    if (bassBoost_ == enabled) return;
    bassBoost_ = enabled;
    if (enabled) configureBass();
    bassL_.reset();
    bassR_.reset();
}

void SnesApu::resetResampler() {
    resamplePrimed_ = false;
    resamplePhase_ = 0.0;
    resamplePrevL_ = resamplePrevR_ = 0;
    std::memset(cubicHistory_, 0, sizeof cubicHistory_);
    cubicCount_ = 0;
}

void SnesApu::BassBiquad::setLowShelf(double sampleRate, double freq, double gainDb, double q) {
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * 3.14159265358979323846 * freq / sampleRate;
    const double cosw = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double sqrtA2alpha = 2.0 * std::sqrt(a) * alpha;
    const double a0 = (a + 1.0) + (a - 1.0) * cosw + sqrtA2alpha;
    b0 = a * ((a + 1.0) - (a - 1.0) * cosw + sqrtA2alpha) / a0;
    b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * cosw) / a0;
    b2 = a * ((a + 1.0) - (a - 1.0) * cosw - sqrtA2alpha) / a0;
    a1 = -2.0 * ((a - 1.0) + (a + 1.0) * cosw) / a0;
    a2 = ((a + 1.0) + (a - 1.0) * cosw - sqrtA2alpha) / a0;
}

s16 SnesApu::BassBiquad::process(s16 x) {
    const double in = static_cast<double>(x);
    const double y = b0 * in + z1;
    z1 = b1 * in - a1 * y + z2;
    z2 = b2 * in - a2 * y;
    double v = y;
    if (v > 28000.0)
        v = 28000.0 + (v - 28000.0) * 0.25;
    else if (v < -28000.0)
        v = -28000.0 + (v + 28000.0) * 0.25;
    return static_cast<s16>(std::clamp<long>(std::lround(v), -32768, 32767));
}

void SnesApu::configureBass() {
    bassL_.setLowShelf(static_cast<double>(kAudioSampleRate), 160.0, 12.0, 0.707);
    bassR_.setLowShelf(static_cast<double>(kAudioSampleRate), 160.0, 12.0, 0.707);
}

void SnesApu::stepTimers() {
    static constexpr u32 kTimerFrequency[3] = { 128, 128, 16 };
    const bool globalEnable = (testReg_ & 0x08) != 0;
    const bool globalDisable = (testReg_ & 0x01) != 0;
    for (int i = 0; i < 3; ++i) {
        Timer& timer = timers_[i];
        if (!timer.enable) continue; // disabled timers hold TnOUT/divider reset
        timer.stage0 += 2; // two SPC clocks per CPU cycle
        if (timer.stage0 >= kTimerFrequency[i]) {
            timer.stage0 -= kTimerFrequency[i];
            timer.stage1 = !timer.stage1;
            bool level = timer.stage1;
            if (!globalEnable || globalDisable) level = false;
            const bool oldLine = timer.line;
            timer.line = level;
            if (oldLine && !level && timer.enable) {
                if (++timer.stage2 == timer.target) {
                    timer.stage2 = 0;
                    timer.stage3 = static_cast<u8>((timer.stage3 + 1) & 0x0F);
                }
            }
        }
    }
}

void SnesApu::emitOutputFrame(s16 left, s16 right) {
    if (bassBoost_) {
        left = bassL_.process(left);
        right = bassR_.process(right);
    }
    ++audioFrames_;
    const int al = std::abs(static_cast<int>(left));
    const int ar = std::abs(static_cast<int>(right));
    if (al > audioPeak_) audioPeak_ = al;
    if (ar > audioPeak_) audioPeak_ = ar;
    audioSumSquares_ += static_cast<double>(left) * left + static_cast<double>(right) * right;
    if (left != 0 || right != 0) ++nonZeroAudioFrames_;
    if (!audioMixer_) return;
    outBuffer_[outBufferFrames_ * 2] = left;
    outBuffer_[outBufferFrames_ * 2 + 1] = right;
    ++outBufferFrames_;
    if (outBufferFrames_ >= kOutBufferFrames) flushAudio();
}

void SnesApu::flushAudio() {
    if (!audioMixer_ || outBufferFrames_ <= 0) {
        outBufferFrames_ = 0;
        return;
    }
    if (!audioMixer_->push(outBuffer_, static_cast<u32>(outBufferFrames_))) {
        droppedAudioFrames_ += static_cast<u64>(outBufferFrames_);
    }
    outBufferFrames_ = 0;
}

void SnesApu::emitDspSample(s16 left, s16 right) {
    constexpr double kPhaseStep = 32000.0 / static_cast<double>(kAudioSampleRate);
    if (highQualityAudio_) {
        // 4-point Catmull-Rom cubic interpolation with one input sample of
        // look-ahead (the interval histogram[1]..hist[2] has both
        // neighbours hist[0] and hist[3] available).
        for (int c = 0; c < 2; ++c) {
            cubicHistory_[c][0] = cubicHistory_[c][1];
            cubicHistory_[c][1] = cubicHistory_[c][2];
            cubicHistory_[c][2] = cubicHistory_[c][3];
            cubicHistory_[c][3] = (c == 0) ? left : right;
        }
        if (++cubicCount_ < 3) return;
        auto cubic = [](double p0, double p1, double p2, double p3, double t) {
            const double t2 = t * t;
            const double t3 = t2 * t;
            return 0.5 * ((2.0 * p1) + (-p0 + p2) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3);
        };
        while (resamplePhase_ < 1.0) {
            const double t = resamplePhase_;
            const double l = cubic(cubicHistory_[0][0], cubicHistory_[0][1],
                                   cubicHistory_[0][2], cubicHistory_[0][3], t);
            const double r = cubic(cubicHistory_[1][0], cubicHistory_[1][1],
                                   cubicHistory_[1][2], cubicHistory_[1][3], t);
            emitOutputFrame(static_cast<s16>(std::clamp(
                                static_cast<long>(std::lround(l)), -32768L, 32767L)),
                            static_cast<s16>(std::clamp(
                                static_cast<long>(std::lround(r)), -32768L, 32767L)));
            resamplePhase_ += kPhaseStep;
        }
        resamplePhase_ -= 1.0;
        return;
    }
    if (!resamplePrimed_) {
        resamplePrimed_ = true;
        resamplePrevL_ = left;
        resamplePrevR_ = right;
        resamplePhase_ = 0.0;
        return;
    }
    while (resamplePhase_ < 1.0) {
        const double t = resamplePhase_;
        const int l = static_cast<int>(std::lround(resamplePrevL_ +
                                                   (static_cast<double>(left) - resamplePrevL_) * t));
        const int r = static_cast<int>(std::lround(resamplePrevR_ +
                                                   (static_cast<double>(right) - resamplePrevR_) * t));
        emitOutputFrame(static_cast<s16>(std::clamp(l, -32768, 32767)),
                        static_cast<s16>(std::clamp(r, -32768, 32767)));
        resamplePhase_ += kPhaseStep;
    }
    resamplePhase_ -= 1.0;
    resamplePrevL_ = left;
    resamplePrevR_ = right;
}

void SnesApu::spcCycle() {
    --cycleBudget_;
    ++dspCycleCounter_;
    stepTimers();
    if (dspCycleCounter_ >= 32) {
        dspCycleCounter_ = 0;
        s16 left = 0, right = 0;
        dsp_.sample(aram_, left, right);
        emitDspSample(left, right);
    }
}

void SnesApu::startIpl() {
    iplActive_ = true;
    iplState_ = IplState::Init;
    iplClearIndex_ = 0xEF;
}

void SnesApu::stepIpl() {
    switch (iplState_) {
    case IplState::Init:
        if (iplClearIndex_ > 0) {
            aram_[iplClearIndex_] = 0;
            --iplClearIndex_;
            spcCycle();
            spcCycle();
            return;
        }
        apuPort_[0] = 0xAA;
        apuPort_[1] = 0xBB;
        iplState_ = IplState::WaitCC;
        return;
    case IplState::WaitCC:
        for (int i = 0; i < 6; ++i) spcCycle();
        if (hostPort_[0] == 0xCC) iplState_ = IplState::Block;
        return;
    case IplState::Block: {
        for (int i = 0; i < 16; ++i) spcCycle();
        const u16 target = static_cast<u16>(hostPort_[2] | (static_cast<u16>(hostPort_[3]) << 8));
        aram_[0] = static_cast<u8>(target & 0xFF);
        aram_[1] = static_cast<u8>(target >> 8);
        const u8 echo = hostPort_[0];
        const u8 command = hostPort_[1];
        apuPort_[0] = echo;
        if (command == 0) {
            iplActive_ = false;
            iplState_ = IplState::Inactive;
            iplDone_ = true;
            entryPoint_ = target;
            spc_.enterUserCode(target);
            return;
        }
        transferAddr_ = target;
        transferY_ = 0;
        // Baseline after the header/control writes; the first byte's progress
        // and data writes must both happen after this point.
        transferConsumedSeq0_ = portWriteSeq_[0];
        transferConsumedSeq1_ = portWriteSeq_[1];
        iplState_ = IplState::WaitZero;
        return;
    }
    case IplState::WaitZero:
        for (int i = 0; i < 4; ++i) spcCycle();
        if (hostPort_[0] == 0) {
            transferY_ = 0;
            iplState_ = IplState::Transfer;
        }
        return;
    case IplState::Transfer: {
        const u8 port = hostPort_[0];
        if (port == transferY_) {
            // CPU uploaders may write data first then index (test ROM/SMW)
            // or index first then data (MK3/UMK3), with APU cycles advancing
            // between the two stores. Only capture once both port writes for
            // this byte have occurred since the previous byte was consumed.
            if (portWriteSeq_[0] <= transferConsumedSeq0_ ||
                portWriteSeq_[1] <= transferConsumedSeq1_) {
                for (int i = 0; i < 4; ++i) spcCycle();
                return;
            }
            for (int i = 0; i < 4; ++i) spcCycle();
            const u8 data = hostPort_[1];
            apuPort_[0] = transferY_;
            transferConsumedSeq0_ = portWriteSeq_[0];
            transferConsumedSeq1_ = portWriteSeq_[1];
            const u16 addr = static_cast<u16>(transferAddr_ + transferY_);
            if ((testReg_ & 0x06) == 0x02) aram_[addr] = data;
            ++bytesUploaded_;
            for (int i = 0; i < 7; ++i) spcCycle();
            const u8 next = static_cast<u8>(transferY_ + 1);
            transferY_ = next;
            if (next == 0) {
                transferAddr_ = static_cast<u16>(transferAddr_ + 0x100);
                aram_[0] = static_cast<u8>(transferAddr_ & 0xFF);
                aram_[1] = static_cast<u8>(transferAddr_ >> 8);
            }
        } else {
            for (int i = 0; i < 4; ++i) spcCycle();
            if (static_cast<s8>(static_cast<u8>(transferY_ - port)) < 0) {
                iplState_ = IplState::Block;
            }
        }
        return;
    }
    case IplState::Inactive:
    default:
        iplActive_ = false;
        return;
    }
}

void SnesApu::runSpcCycles(u32 cycles) {
    cycleBudget_ += static_cast<s64>(cycles);
    while (cycleBudget_ > 0) {
        if (spc_.halted()) {
            spcCycle();
            continue;
        }
        if (iplActive_) {
            stepIpl();
            continue;
        }
        if ((control_ & 0x80) && spc_.pc() == 0xFFC0) {
            startIpl();
            continue;
        }
        spc_.step();
    }
    flushAudio();
}

u8 SnesApu::readIo(u16 address) {
    switch (address & 0xFF) {
    case 0xF0:
    case 0xF1:
        return 0;
    case 0xF2:
        return dspAddr_;
    case 0xF3:
        return dsp_.readReg(dspAddr_);
    case 0xF4:
    case 0xF5:
    case 0xF6:
    case 0xF7:
        return hostPort_[address & 3];
    case 0xF8: return aux4_;
    case 0xF9: return aux5_;
    case 0xFA:
    case 0xFB:
    case 0xFC:
        return 0;
    case 0xFD:
    case 0xFE:
    case 0xFF: {
        const int idx = (address & 0xFF) - 0xFD;
        const u8 value = timers_[idx].stage3;
        timers_[idx].stage3 = 0;
        return value;
    }
    default:
        return 0;
    }
}

void SnesApu::writeIo(u16 address, u8 value) {
    switch (address & 0xFF) {
    case 0xF0:
        if ((spc_.psw() & 0x20) == 0) testReg_ = value;
        break;
    case 0xF1: {
        const u8 newEnable = value & 7;
        for (int i = 0; i < 3; ++i) {
            const bool now = (newEnable & (1u << i)) != 0;
            timers_[i].enable = now;
            // CONTROL bits 0-2: 0 = disable, set TnOUT=0 and reload divider.
            // A disabled timer therefore starts fresh when later enabled.
            if (!now) {
                timers_[i].stage0 = 0;
                timers_[i].stage1 = false;
                timers_[i].stage2 = 0;
                timers_[i].stage3 = 0;
            }
        }
        // Bits 4-5 reset the SPC-side CPUIO input latches (main CPU -> SPC
        // hostPort_), NOT the SPC->main output latches. Clearing apuPort_
        // here used to destroy acknowledgements during driver handshakes.
        if (value & 0x10) {
            hostPort_[0] = 0;
            hostPort_[1] = 0;
        }
        if (value & 0x20) {
            hostPort_[2] = 0;
            hostPort_[3] = 0;
        }
        control_ = value;
        break;
    }
    case 0xF2:
        dspAddr_ = value;
        break;
    case 0xF3:
        if (!(dspAddr_ & 0x80)) dsp_.writeReg(dspAddr_, value);
        break;
    case 0xF4:
    case 0xF5:
    case 0xF6:
    case 0xF7:
        apuPort_[address & 3] = value;
        break;
    case 0xF8:
        aux4_ = value;
        break;
    case 0xF9:
        aux5_ = value;
        break;
    case 0xFA:
        timers_[0].target = value;
        break;
    case 0xFB:
        timers_[1].target = value;
        break;
    case 0xFC:
        timers_[2].target = value;
        break;
    default:
        break;
    }
}

u8 SnesApu::spcRead(u16 address) {
    if ((address & 0xFFF0) == 0x00F0) return readIo(address);
    if (address >= 0xFFC0 && (control_ & 0x80)) return 0; // boot ROM read (not used by drivers)
    if (testReg_ & 0x04) return 0x5A; // RAM disabled/crashed
    return aram_[address];
}

void SnesApu::spcWrite(u16 address, u8 value) {
    // TEST bit1 = RAM write enable (reset default 1), bit2 = crash/disable.
    const bool ramWritable = (testReg_ & 0x02) != 0;
    if (ramWritable && !(testReg_ & 0x04)) aram_[address] = value;
    if ((address & 0xFFF0) == 0x00F0) writeIo(address, value);
}

} // namespace RetroRecomp::snes
