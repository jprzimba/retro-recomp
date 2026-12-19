#include "megadrive/runtime/machine.h"
#include "megadrive/hardware/audio/ym2612.h"
#include "megadrive/hardware/audio/psg.h"
#include "megadrive/hardware/z80/z80.h"
#include "megadrive/recompiler/ir/ir_builder.h"
#include "megadrive/recompiler/ir/ir_interp.h"
#include "megadrive/recompiler/ir/optimizer.h"
#include "megadrive/game_id.h"
#include "common/log.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cctype>

namespace RetroRecomp {

namespace {
constexpr u32 kLines = kLinesPerFrameNtsc;
constexpr u32 kFrameCycles = kM68kFrameCycles;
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

bool Machine::loadRomFromMemory(std::vector<u8> data, const std::string& sourceName,
                                std::string& error) {
    if (!rom_.loadFromMemory(std::move(data), sourceName)) {
        error = "Failed to read embedded ROM";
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
    if (!rom_.size()) {
        error = "No ROM loaded";
        return false;
    }
    // Might and Magic III's dump declares no battery SRAM (header fields
    // at $1B0 are blank) but the game probes $200001 at new-game init
    // and halts with "Could not initialize Battery RAM" when nothing
    // answers. Force the standard 64 KiB byte-odd window for this hash
    // (same per-game pattern as the Slam Dunk version override below).
    if (identifyGame(rom_.sha256) == GameId::MightAndMagicIII) {
        rom_.header.sramPresent = true;
        rom_.header.sramType = 0xF8;
        rom_.header.sramStart = 0x200001;
        rom_.header.sramEnd = 0x20FFFF;
    }
    bus_.init(&rom_);
    {
        // Console version register (0xA10001): Japan NTSC = 0x00, export NTSC
        // (USA) = 0x80, export PAL (Europe) = 0xC0. Bit 7 marks an overseas
        // console and bit 6 marks the 50 Hz PAL clock; region strings without
        // J/U/E default to USA.
        std::string region = rom_.header.region;
        for (char& ch : region) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        u8 version = 0x80;
        bool hasJ = region.find('J') != std::string::npos;
        bool hasU = region.find('U') != std::string::npos;
        bool hasE = region.find('E') != std::string::npos;
        if (hasJ && !hasU && !hasE)
            version = 0x00;
        else if (hasE && !hasJ && !hasU)
            version = 0xC0;
        // Slam Dunk (JP dump, non-standard region string "1") checks
        // $A10001 bits 7-6 and halts forever on its NTSC-only splash
        // unless the console reports Japan (0x00). Its header region
        // byte contains no J/U/E letter, so the heuristic above maps
        // it to USA and the game never boots stock.
        if (identifyGame(rom_.sha256) == GameId::SlamDunk) version = 0x00;
        // Phantom 2040's header region is the digit-only string "8":
        // the heuristic maps it to USA (0x80, code 2), whose table entry
        // rejects bit-3-only regions and self-loops forever at $0464.
        // Kega Fusion boots it with a PAL console (-eur) but not USA:
        // a PAL console reports export+PAL (0xC0, code 3), whose table
        // entry accepts the bit-3 region. Report 0xC0 for this hash
        // (same class as the Slam Dunk override above).
        if (identifyGame(rom_.sha256) == GameId::Phantom2040) version = 0xC0;
        // Asterix and the Power of the Gods has the same digit-only
        // region "8" header and the same PAL/French-SEGA splash halt
        // under USA (0x80) and PAL-only (0x40): only export+PAL (0xC0,
        // code 3) accepts it, exactly as Phantom 2040 above.
        if (identifyGame(rom_.sha256) == GameId::AsterixAndThePowerOfTheGods)
            version = 0xC0;
        bus_.setVersion(version);
        // A PAL console reports bit 6 (0x40) in the version byte; both the
        // export PAL (0xC0) and hypothetical domestic PAL values mean 50 Hz.
        bus_.vdp().setPal((version & 0x40) != 0);
    }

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
        // Deliver/wake on a pending interrupt before honouring STOP
        // (same ordering fix as Jit::run; see jit.cpp).
        if (pendingLevel > 0) {
            if (m68k_take_interrupt(state_, pendingLevel, pendingVector)) {
                pendingLevel = 0;
            } else if (state_.stopped) {
                state_.stopped = false;
                pendingLevel = 0;
            }
        }
        if (state_.stopped) return true;
        if (state_.exc != 0) {
            u16 vec = state_.exc;
            state_.exc = 0;
            m68k_take_exception(state_, vec);
            continue;
        }
        const u8* image = rom_.data.data();
        size_t imageSize = rom_.data.size();
        u32 memBase = 0;
        // The PC is 32 bits wide but the address bus is 24 bits: mask
        // before range tests or a vector-table address such as
        // $FFFFF608 (full long from the table) misses the RAM window,
        // the builder fails, and the guest takes an illegal-instruction
        // exception into the crash vector at $200 (Sonic 3 demo 2).
        // Build from the canonical pc24 (same as the JIT): a vector
        // long with the vector number in the top byte ($1E000802,
        // Tecmo Super Hockey) must fetch $000802 from the ROM image.
        const u32 pc24 = state_.pc & 0xFFFFFFu;
        if (pc24 >= rom_.size() && pc24 >= 0xE00000u) {
            image = bus_.ram();
            imageSize = bus_.ramSize();
            memBase = pc24 & 0xFF0000u;
        }
        auto built = ir::buildBlock(image, imageSize, pc24, {}, memBase);
        if (!built.ok) {
            state_.exc = 4;
            if (++guard > 1000) return false;
            continue;
        }
        ir::optimize(built.block);
        u32 before = state_.pc;
        const u32 cyclesBefore = state_.cycles;
        // Charge the block's cycles before executing it, matching the
        // generated code (codegen emits the block cycle add in the
        // prologue). Helpers that read the current cycle position inside a
        // block (VDP HV counter, HBlank status, DMA-busy test) then see the
        // same time in both engines. Charging after the block made EA
        // Hockey's RNG seed read at $00E1E8 ($C00008 -> $DAE0) differ
        // between JIT and interpreter and derailed its live match.
        state_.cycles += built.block.cycles;
        ir::executeBlock(state_, built.block);
        // Helpers executed during the block may charge extra cycles (the
        // 68000 halt during 68k-to-VDP DMA); totalCycles must include them
        // or the VDP DMA-busy windows would drift in interpreted mode.
        state_.totalCycles += state_.cycles - cyclesBefore;
        if (blockObserver_) blockObserver_(state_);
        if (state_.pc == before && built.block.cycles == 0) return false;
        if (++guard > 300000) return false;
    }
    return true;
}

void Machine::setSoundVolumes(int musicPercent, int sfxPercent) {
    if (ym2612_) ym2612_->setVolumes(musicPercent, sfxPercent);
    if (psg_) psg_->setVolume(sfxPercent);
}

void Machine::setHighQualityAudio(bool on) {
    if (ym2612_) ym2612_->setHighQuality(on);
}

void Machine::setBassBoost(bool on) {
    bassBoost_ = on;
    // Low-shelf: +12 dB below ~160 Hz, smooth first-order-ish slope. 160 Hz
    // puts the lift where even small speakers reproduce it.
    bassL_.setLowShelf(static_cast<double>(kAudioSampleRate), 160.0, 12.0, 0.707);
    bassR_.setLowShelf(static_cast<double>(kAudioSampleRate), 160.0, 12.0, 0.707);
    bassL_.reset();
    bassR_.reset();
}

void AudioBiquad::setLowShelf(double sampleRate, double freq, double gainDb, double q) {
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

s16 AudioBiquad::process(s16 x) {
    const double in = static_cast<double>(x);
    const double y = b0 * in + z1;
    z1 = b1 * in - a1 * y + z2;
    z2 = b2 * in - a2 * y;
    // Gentle saturation instead of hard clipping: a boosted low end can push
    // peaks past full scale, and a soft knee is far less harsh than wrapping.
    double v = y;
    if (v > 28000.0)
        v = 28000.0 + (v - 28000.0) * 0.25;
    else if (v < -28000.0)
        v = -28000.0 + (v + 28000.0) * 0.25;
    return static_cast<s16>(std::clamp<long>(std::lround(v), -32768, 32767));
}

void Machine::runFrame(const InputState& input) {
    if (!started_ || !running_) return;
    LARGE_INTEGER freq, begin, end;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&begin);

    bus_.controllers().setButtons(0, input.port1);
    bus_.controllers().setButtons(1, input.port2);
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

        // The VDP interrupt lines are level-sensitive: a pending
        // interrupt stays asserted until the 68000 accepts it (its
        // interrupt mask is below the level) or software clears it by
        // reading the status register. Consuming it unconditionally at
        // the line start dropped interrupts presented while SR masked
        // them (e.g. HInts expiring during a VBlank callback that runs
        // with SR=$2700), which phase-shifted 3 Ninjas Kick Back's
        // display-enable HInterrupt into the active picture.
        // The Z80 INT pin follows the VBlank edge directly, not 68k
        // acceptance of IRQ6: a driver that masks the 68k interrupt
        // while waiting for a sound-command reply still needs its
        // per-frame Z80 interrupt (Uncharted Waters boot deadlock).
        if (z80 && bus_.vdp().takeZ80Vint()) z80->requestInterrupt(true);

        int level = 0;
        u32 vector = 0;
        const int intMask = (state_.sr >> 8) & 7;
        if (bus_.vdp().vintPending() && intMask < 6) {
            bus_.vdp().takeVint();
            level = 6;
            vector = 24 + 6;
        } else if (bus_.vdp().hintPending() && intMask < 4) {
            bus_.vdp().takeHint();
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
            // NOTE: the YM2612's /IRQ pin is not connected to the Z80 on
            // Genesis hardware; its timers are polling-only (status flags
            // cleared via register $27 reset bits / status reads). The
            // delivery mode is selectable for diagnostics (MD_YM_IRQ:
            // 0 = none (default), 1 = level, 2 = acknowledge-clear);
            // see the Sonic 3 timer-IRQ investigation in
            // docs/COMPATIBILITY.md (defect 29).
            {
                static const int ymIrqMode = [] {
                    const char* e = std::getenv("MD_YM_IRQ");
                    return e ? std::atoi(e) : 0;
                }();
                if (ymIrqMode == 1 && ym && ym->irqPending()) {
                    z80->requestInterrupt(true);
                } else if (ymIrqMode == 2 && ym && ym->irqPending()) {
                    z80->requestInterrupt(true);
                    ym->clearTimerFlags();
                }
            }
            // z80->cycles() is cumulative across frames, so the target must
            // be too: totalCycles_ advances by exactly kFrameCycles per
            // frame (added at the end of runFrame), giving the frame index.
            const u64 frameBase = static_cast<u64>(totalCycles_ / kFrameCycles) * kZ80FrameCycles;
            const u64 ztarget = frameBase +
                (static_cast<u64>(kZ80FrameCycles) * (line + 1)) / kLines;
            u64 remaining = ztarget > z80->cycles() ? ztarget - z80->cycles() : 0;
            if (remaining) z80->run(static_cast<int>(remaining));
        }

        if (line < kLinesPerFrameNtsc && !std::getenv("MD_NO_RENDER")) {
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
            if (bassBoost_) {
                for (int i = 0; i < samples; ++i) {
                    audioScratch[i * 2] = bassL_.process(audioScratch[i * 2]);
                    audioScratch[i * 2 + 1] = bassR_.process(audioScratch[i * 2 + 1]);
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

} // namespace RetroRecomp
