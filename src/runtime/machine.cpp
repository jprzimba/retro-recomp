#include "runtime/machine.h"
#include "hardware/audio/ym2612.h"
#include "hardware/audio/psg.h"
#include "hardware/z80/z80.h"
#include "recompiler/ir/ir_builder.h"
#include "recompiler/ir/ir_interp.h"
#include "recompiler/ir/optimizer.h"
#include "common/log.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace md {

namespace {
constexpr u32 kLines = kLinesPerFrameNtsc;
constexpr u32 kFrameCycles = 128006; // 7670453 Hz / 59.922751 Hz
constexpr u32 kZ80FrameCycles = 59736; // 3579545 Hz / 59.922751 Hz
}

Machine::Machine() = default;
Machine::~Machine() = default;

bool Machine::loadRom(const std::string& path, std::string& error) {
    if (!rom_.load(path)) {
        error = "Failed to read ROM file: " + path;
        return false;
    }
    if (!rom_.header.valid) {
        error = "ROM validation failed: " + rom_.header.validationMessage;
        return false;
    }
    error.clear();
    return true;
}

bool Machine::start(std::string& error) {
    if (!rom_.size()) { error = "No ROM loaded"; return false; }
    bus_.init(&rom_);

    z80_ = std::make_unique<Z80>();
    z80_->init(&bus_);
    bus_.setZ80(z80_.get());
    ym2612_ = std::make_unique<Ym2612>();
    ym2612_->init(7670453);
    ym2612_->setSampleRate(kAudioSampleRate);
    bus_.setYm2612(ym2612_.get());
    psg_ = std::make_unique<Psg>();
    psg_->init(3579545);
    psg_->setSampleRate(kAudioSampleRate);
    bus_.setPsg(psg_.get());

    state_ = {};
    state_.bus = &bus_;
    bus_.setCpuState(&state_);
    jit_.init(&rom_, &state_);
    audioMixer_.reset();
    audioAccumulator_ = 0.0;
    framebuffer_.clear();
    frameCount_ = 0;
    totalCycles_ = 0;
    lastAudioSamples_ = 0;
    droppedAudioSamples_ = 0;
    reset();
    started_ = true;
    running_ = true;
    error.clear();
    return true;
}

void Machine::reset() {
    bus_.reset();
    state_ = {};
    state_.bus = &bus_;
    bus_.setCpuState(&state_);
    state_.pc = rom_.read32(4) & 0xFFFFFF;
    state_.a[7] = rom_.read32(0);
    state_.sr = 0x2700;
    state_.flagZ = 1;
    state_.cycles = 0;
    jit_.reset();
    jit_.init(&rom_, &state_);
    bus_.z80()->reset();
    framebuffer_.clear();
    audioMixer_.reset();
    audioAccumulator_ = 0.0;
    logInfo("Machine reset: PC=$%06X SP=$%08X", state_.pc, state_.a[7]);
}

bool Machine::runCpuInterpreted(u32 targetCycles, int pendingLevel, u32 pendingVector) {
    u32 guard = 0;
    while (state_.cycles < targetCycles) {
        if (state_.stopped) return true;
        if (state_.exc != 0) {
            u16 vec = state_.exc;
            state_.exc = 0;
            m68k_take_exception(state_, vec);
            continue;
        }
        if (pendingLevel > 0) {
            if (m68k_take_interrupt(state_, pendingLevel, pendingVector)) pendingLevel = 0;
        }
        auto built = ir::buildBlock(rom_.data.data(), rom_.data.size(), state_.pc);
        if (!built.ok) {
            state_.exc = 4;
            if (++guard > 1000) return false;
            continue;
        }
        ir::optimize(built.block);
        u32 before = state_.pc;
        ir::executeBlock(state_, built.block);
        state_.cycles += built.block.cycles;
        if (blockObserver_) blockObserver_(state_);
        if (state_.pc == before && built.block.cycles == 0) return false;
        if (++guard > 300000) return false;
    }
    return true;
}

void Machine::runFrame(const InputState& input) {
    if (!started_ || !running_) return;
    LARGE_INTEGER freq, begin, end;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&begin);

    bus_.controllers().setButtons(0, input.port1 ? input.port1 : 0x0FFF);
    bus_.controllers().setButtons(1, input.port2 ? input.port2 : 0x0FFF);
    bus_.vdp().beginFrame();

    auto* z80 = bus_.z80();
    auto* ym = bus_.ym2612();
    auto* psg = bus_.psg();
    s16 audioScratch[32 * 2] = {};

    for (u32 line = 0; line < kLines; ++line) {
        bus_.vdp().beginLine(static_cast<int>(line));
        if (std::getenv("MD_DEBUG_LINES")) {
            logInfo("line %u pc=$%06X cycles=%u", line, state_.pc, state_.cycles);
        }

        int level = 0;
        u32 vector = 0;
        if (bus_.vdp().takeVint()) {
            level = 6;
            vector = 24 + 6;
            if (z80) z80->requestInterrupt(true);
        } else if (bus_.vdp().takeHint()) {
            level = 4;
            vector = 24 + 4;
        }

        u32 lineTarget = static_cast<u32>((static_cast<u64>(kFrameCycles) * (line + 1)) / kLines);
        if (!runCpuSlice(lineTarget, level, vector)) {
            lastError_ = jit_.lastError();
            running_ = false;
            break;
        }

        if (z80 && bus_.z80ResetReleased() && !bus_.z80BusGranted()) {
            u32 ztarget = static_cast<u32>((static_cast<u64>(kZ80FrameCycles) * (line + 1)) / kLines);
            u32 remaining = ztarget > z80->cycles() ? static_cast<u32>(ztarget - z80->cycles()) : 0;
            if (remaining) z80->run(static_cast<int>(remaining));
        }

        if (line < kLinesPerFrameNtsc) {
            int activeWidth = bus_.vdp().renderLine(static_cast<int>(line),
                                                    framebuffer_.row(std::min<int>(static_cast<int>(line), FrameBuffer::Height - 1)));
            (void)activeWidth;
        }

        // Audio: generate a fractional number of samples per scanline.
        audioAccumulator_ += static_cast<double>(kAudioSampleRate) / kTargetFrameRate / kLines;
        int samples = static_cast<int>(audioAccumulator_);
        audioAccumulator_ -= samples;
        if (samples > 0) {
            if (samples > 32) samples = 32;
            std::fill(std::begin(audioScratch), std::end(audioScratch), static_cast<s16>(0));
            if (ym) ym->generate(audioScratch, samples);
            if (psg) {
                s16 psgScratch[32 * 2] = {};
                psg->generate(psgScratch, samples);
                for (int i = 0; i < samples * 2; ++i) {
                    int v = audioScratch[i] + psgScratch[i] / 2;
                    audioScratch[i] = static_cast<s16>(std::clamp(v, -32768, 32767));
                }
            }
            if (!audioMixer_.push(audioScratch, static_cast<u32>(samples)))
                droppedAudioSamples_ += static_cast<u64>(samples);
            lastAudioSamples_ = static_cast<u32>(samples);
        }
    }

    bus_.vdp().endFrame();
    state_.cycles = 0; // frame-relative clock
    totalCycles_ += kFrameCycles;
    ++frameCount_;

    QueryPerformanceCounter(&end);
    lastFrameMs_ = (static_cast<double>(end.QuadPart - begin.QuadPart) * 1000.0) /
                   static_cast<double>(freq.QuadPart);
    logDebug("frame %llu end pc=$%06X vdp=%02X/%02X crcram=%u", frameCount_, state_.pc,
             bus_.vdp().registers()[0], bus_.vdp().registers()[1], bus_.vdp().frameCount());
}

} // namespace md
