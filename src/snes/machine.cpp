#include "snes/machine.h"
#include "snes/cpu/interp.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <cmath>

namespace RetroRecomp::snes {

SnesMachine::SnesMachine() { reset(); }

bool SnesMachine::loadRom(const SnesRom& rom) {
    rom_ = rom;
    if (!bus_.load(rom)) return false;
    bus_.setIo(this);
    reset();
    return true;
}

bool SnesMachine::loadRomData(std::vector<u8> rawImage, bool hiRom, u32 sramSize) {
    rom_ = SnesRom{};
    rom_.data = rawImage;
    rom_.sha256 = "";
    rom_.info.mapMode = hiRom ? SnesMapMode::HiRom : SnesMapMode::LoRom;
    rom_.info.valid = true;
    if (!bus_.loadRaw(std::move(rawImage), hiRom, sramSize)) return false;
    bus_.setIo(this);
    reset();
    return true;
}

void SnesMachine::reset() {
    ppu_.reset();
    audioMixer_.reset();
    apu_.setAudioMixer(&audioMixer_);
    apu_.reset();
    if (!bus_.wram().empty()) std::fill(bus_.wram().begin(), bus_.wram().end(), static_cast<u8>(0));
    if (!bus_.sram().empty()) std::fill(bus_.sram().begin(), bus_.sram().end(), static_cast<u8>(0));
    cpu_ = SnesCpuState{};
    jit_.reset();
    jit_.init(&bus_, &cpu_);
    snesCpuReset(cpu_, bus_);
    nmitimen_ = 0;
    wrio_ = 0xFF;
    vblankFlag_ = false;
    nmiFlag_ = false;
    mpyA_ = mpyB_ = 0xFF;
    mpyResult_ = 0;
    dividend_ = 0;
    divisor_ = 0xFF;
    quotient_ = 0;
    remResult_ = 0;
    std::memset(htime_, 0, sizeof htime_);
    std::memset(vtime_, 0, sizeof vtime_);
    hdmaen_ = 0;
    memsel_ = 0;
    std::memset(dmaRegs_, 0xFF, sizeof dmaRegs_);
    wmAddr_ = 0;
    pad_ = 0;
    std::memset(joyRegs_, 0, sizeof joyRegs_);
    serialData_ = 0;
    serialBit_ = 0;
    serialLatch_ = false;
    hdmaWindowLinesValid_ = false;
    std::memset(hdmaWindowLines_, 0, sizeof hdmaWindowLines_);
    frames_ = 0;
    totalCycles_ = 0;
    frameApuMainCycles_ = 0;
    apuCycleAccumulator_ = 0.0;
    lastAudioSamples_ = 0;
    std::fill(framebuffer_.pixels.begin(), framebuffer_.pixels.end(), 0xFF000000u);
}

void SnesMachine::loadJoypad(u16 pad, u16 pad2) {
    pad_ = pad;
    if (nmitimen_ & 0x01) {
        joyRegs_[0] = static_cast<u8>(pad & 0xFF);
        joyRegs_[1] = static_cast<u8>(pad >> 8);
        joyRegs_[2] = static_cast<u8>(pad2 & 0xFF);
        joyRegs_[3] = static_cast<u8>(pad2 >> 8);
    }
    for (int i = 4; i < 8; ++i) joyRegs_[i] = 0;
}

void SnesMachine::runCpuTo(u32 targetCycles) {
    if (useJit_) {
        jit_.run(targetCycles);
        return;
    }
    while (!cpu_.waiting && !cpu_.stopped && cpu_.cycles < targetCycles) {
        const SnesStepResult r = snesCpuStep(cpu_);
        if (!r.ok) {
            cpu_.stopped = 1;
            break;
        }
    }
}

void SnesMachine::runDma(u8 mask) {
    static const int kUnitBytes[8] = {1, 2, 2, 4, 4, 4, 2, 4};
    static const u8 kPattern[8][4] = {
        {0, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 1, 1},
        {0, 1, 2, 3}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 1},
    };
    for (int ch = 0; ch < 8; ++ch) {
        if (!(mask & (1u << ch))) continue;
        const u8 ctrl = dmaRegs_[ch][0];
        const u8 dest = dmaRegs_[ch][1];
        u32 src = static_cast<u32>(dmaRegs_[ch][2]) | (static_cast<u32>(dmaRegs_[ch][3]) << 8) |
                  (static_cast<u32>(dmaRegs_[ch][4]) << 16);
        u32 remaining = static_cast<u32>(dmaRegs_[ch][5]) | (static_cast<u32>(dmaRegs_[ch][6]) << 8);
        if (remaining == 0) remaining = 0x10000;
        const int mode = ctrl & 7;
        const int unit = kUnitBytes[mode];
        const int step = (ctrl >> 3) & 3; // 0 increment, 2 decrement, 1/3 fixed
        while (remaining > 0) {
            for (int j = 0; j < unit && remaining > 0; ++j) {
                const u8 value = bus_.read(src);
                const u8 bbus = static_cast<u8>((dest + kPattern[mode][j]) & 0xFF);
                write(0x2100u | bbus, value);
                if (step == 0) src = (src + 1) & 0xFFFFFF;
                else if (step == 2) src = (src - 1) & 0xFFFFFF;
                --remaining;
            }
        }
        dmaRegs_[ch][2] = static_cast<u8>(src & 0xFF);
        dmaRegs_[ch][3] = static_cast<u8>((src >> 8) & 0xFF);
        dmaRegs_[ch][4] = static_cast<u8>((src >> 16) & 0xFF);
        dmaRegs_[ch][5] = static_cast<u8>(remaining & 0xFF);
        dmaRegs_[ch][6] = static_cast<u8>((remaining >> 8) & 0xFF);
    }
}

void SnesMachine::setSoundVolumes(int musicPercent, int sfxPercent) {
    apu_.setMusicVolume(musicPercent);
    apu_.setSfxVolume(sfxPercent);
}

void SnesMachine::syncApu(u32 mainCpuCycles) {
    if (mainCpuCycles <= frameApuMainCycles_) return;
    const u32 delta = mainCpuCycles - frameApuMainCycles_;
    frameApuMainCycles_ = mainCpuCycles;
    // SNES SPC700 CPU cycle is 1.024 MHz (2.048 MHz / 2); the 65C816 core
    // runs at ~3.579545 MHz. 32 SPC cycles produce one 32 kHz DSP sample.
    constexpr double kSpcCpuHz = 1024000.0;
    constexpr double kMainCpuHz = 3579545.0;
    apuCycleAccumulator_ += static_cast<double>(delta) * (kSpcCpuHz / kMainCpuHz);
    const u32 spcCycles = static_cast<u32>(apuCycleAccumulator_);
    if (spcCycles == 0) return;
    apuCycleAccumulator_ -= static_cast<double>(spcCycles);
    apu_.runSpcCycles(spcCycles);
}

void SnesMachine::runFrame(u16 joypad, u16 joypad2) {
    loadJoypad(joypad, joypad2);
    cpu_.cycles = 0;
    frameApuMainCycles_ = 0;
    // Visible display period: the game prepares the current frame right
    // after the previous NMI (HDMA tables, palettes, scrolls) and then idles.
    // Render before VBlank/NMI so the framebuffer reflects the state that the
    // PPU scanned out instead of an in-progress next-frame update.
    runCpuTo(kSnesVisibleCpuCycles);
    ppu_.setVBlank(false);
    runHdmaWindows();
    ppu_.render(framebuffer_, hdmaWindowLinesValid_ ? hdmaWindowLines_ : nullptr);

    // VBlank / NMI for the following frame.
    ppu_.setVBlank(true);
    vblankFlag_ = true;
    if (cpu_.waiting) cpu_.cycles = kSnesVisibleCpuCycles;
    if (nmitimen_ & 0x80) {
        nmiFlag_ = true;
        if (!cpu_.stopped) snesCpuNmi(cpu_, bus_);
    }
    runCpuTo(kSnesFrameCpuCycles);
    const u32 apuTarget = cpu_.cycles > kSnesFrameCpuCycles ? cpu_.cycles : kSnesFrameCpuCycles;
    const u64 framesBefore = apu_.audioFrames();
    syncApu(apuTarget);
    lastAudioSamples_ = static_cast<u32>(apu_.audioFrames() - framesBefore);
    ppu_.setVBlank(false);
    ++frames_;
    totalCycles_ += cpu_.cycles;
}

void SnesMachine::runHdmaWindows() {
    hdmaWindowLinesValid_ = false;
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
        for (int i = 0; i < 4; ++i) hdmaWindowLines_[y][i] = ppu_.wh(i);
    }
    if (hdmaen_ == 0) return;
    static const int kUnit[8] = {1, 2, 2, 4, 4, 4, 2, 4};
    static const u8 kPattern[8][4] = {
        {0, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 1, 1},
        {0, 1, 2, 3}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 1},
    };
    for (int ch = 0; ch < 8; ++ch) {
        if (!(hdmaen_ & (1u << ch))) continue;
        const u8 ctrl = dmaRegs_[ch][0];
        const u8 bbad = dmaRegs_[ch][1];
        const bool indirect = (ctrl & 0x40) != 0;
        const int mode = ctrl & 7;
        const int unit = kUnit[mode];
        const u8 tableBank = dmaRegs_[ch][4];
        u16 tableAddr = static_cast<u16>(dmaRegs_[ch][2] | (dmaRegs_[ch][3] << 8));
        const u8 dataBankFixed = dmaRegs_[ch][7];
        int remaining = 0;
        int entryCount = 0;
        bool multi = false;
        bool done = false;
        u8 dataBank = dataBankFixed;
        u16 dataAddr = 0;
        for (int y = 0; y < SnesFramebuffer::kHeight && !done; ++y) {
            if (remaining == 0) {
                const u8 hdr = bus_.read((static_cast<u32>(tableBank) << 16) | tableAddr);
                ++tableAddr;
                if (hdr == 0) {
                    done = true;
                    break;
                }
                // Bit 7 set: transfer a distinct unit on each of the count
                // lines. Clear: transfer one unit on the first line, then
                // pause for count-1 lines.
                multi = (hdr & 0x80) != 0;
                remaining = hdr & 0x7F;
                if (remaining == 0) remaining = 128;
                entryCount = remaining;
                if (indirect) {
                    const u8 lo = bus_.read((static_cast<u32>(tableBank) << 16) | tableAddr);
                    ++tableAddr;
                    const u8 hi = bus_.read((static_cast<u32>(tableBank) << 16) | tableAddr);
                    ++tableAddr;
                    dataAddr = static_cast<u16>(lo | (hi << 8));
                    dataBank = dataBankFixed;
                } else {
                    dataBank = tableBank;
                    dataAddr = tableAddr;
                    const u32 advance =
                        static_cast<u32>(unit) * (multi ? static_cast<u32>(remaining) : 1u);
                    tableAddr = static_cast<u16>(tableAddr + advance);
                }
            }
            const bool transfer = multi || remaining == entryCount;
            if (transfer) {
                for (int j = 0; j < unit; ++j) {
                    const u8 val = bus_.read((static_cast<u32>(dataBank) << 16) |
                                             static_cast<u16>(dataAddr + j));
                    const u8 reg = static_cast<u8>((bbad + kPattern[mode][j]) & 0xFF);
                    if (reg >= 0x26 && reg <= 0x29) {
                        hdmaWindowLines_[y][reg - 0x26] = val;
                        hdmaWindowLinesValid_ = true;
                    }
                }
                dataAddr = static_cast<u16>(dataAddr + unit);
            }
            --remaining;
        }
    }
}

u8 SnesMachine::read(u32 addr) {
    const u16 off = static_cast<u16>(addr & 0xFFFF);
    if (off >= 0x2100 && off < 0x2140) return ppu_.readReg(static_cast<u8>(off & 0x3F));
    if (off >= 0x2140 && off < 0x2180) {
        syncApu(cpu_.cycles);
        return apu_.readPort((off - 0x2140) & 3);
    }
    if (off == 0x2180) {
        const u8 v = bus_.wram()[wmAddr_ & 0x1FFFF];
        wmAddr_ = (wmAddr_ + 1) & 0x1FFFF;
        return v;
    }
    if (off == 0x4016) {
        u8 bit = 1;
        if (serialBit_ < 16) bit = static_cast<u8>((serialData_ >> (15 - serialBit_)) & 1);
        ++serialBit_;
        return bit;
    }
    if (off == 0x4017) return 0x1C;
    if (off >= 0x4200 && off < 0x4220) {
        switch (off) {
        case 0x4200: return nmitimen_;
        case 0x4201: return wrio_;
        case 0x4202: return mpyA_;
        case 0x4203: return mpyB_;
        case 0x4207: return htime_[0];
        case 0x4208: return htime_[1];
        case 0x4209: return vtime_[0];
        case 0x420A: return vtime_[1];
        case 0x4210: {
            const u8 v = static_cast<u8>((vblankFlag_ ? 0x80 : 0x00) | (nmiFlag_ ? 0x40 : 0x00) | 0x02);
            vblankFlag_ = false;
            nmiFlag_ = false;
            return v;
        }
        case 0x4211: return 0;
        case 0x4212: return static_cast<u8>(ppu_.inVBlank() ? 0x80 : 0x00);
        case 0x4213: return wrio_ & 0x7F;
        case 0x4214: return static_cast<u8>(quotient_ & 0xFF);
        case 0x4215: return static_cast<u8>(quotient_ >> 8);
        case 0x4216: return static_cast<u8>(remResult_ & 0xFF);
        case 0x4217: return static_cast<u8>(remResult_ >> 8);
        default:
            if (off >= 0x4218 && off <= 0x421F) return joyRegs_[off - 0x4218];
            return 0;
        }
    }
    if (off >= 0x4300 && off < 0x4380) {
        const int ch = (off - 0x4300) >> 4;
        const int reg = off & 0x0F;
        return dmaRegs_[ch][reg];
    }
    return 0;
}

void SnesMachine::write(u32 addr, u8 value) {
    const u16 off = static_cast<u16>(addr & 0xFFFF);
    if (off >= 0x2100 && off < 0x2140) {
        ppu_.writeReg(static_cast<u8>(off & 0x3F), value);
        return;
    }
    if (off >= 0x2140 && off < 0x2180) {
        syncApu(cpu_.cycles);
        apu_.writePort((off - 0x2140) & 3, value);
        return;
    }
    if (off == 0x2180) {
        bus_.wram()[wmAddr_ & 0x1FFFF] = value;
        wmAddr_ = (wmAddr_ + 1) & 0x1FFFF;
        return;
    }
    if (off >= 0x2181 && off <= 0x2183) {
        const u32 shift = static_cast<u32>(off - 0x2181) * 8;
        wmAddr_ = ((wmAddr_ & ~(0xFFu << shift)) | (static_cast<u32>(value) << shift)) & 0x1FFFF;
        return;
    }
    if (off == 0x4016) {
        const bool strobe = (value & 1) != 0;
        if (serialLatch_ && !strobe) {
            serialData_ = pad_;
            serialBit_ = 0;
        }
        serialLatch_ = strobe;
        return;
    }
    if (off >= 0x4200 && off < 0x4220) {
        switch (off) {
        case 0x4200: nmitimen_ = value; break;
        case 0x4201: wrio_ = value; break;
        case 0x4202: mpyA_ = value; break;
        case 0x4203:
            mpyB_ = value;
            mpyResult_ = static_cast<u16>(mpyA_) * static_cast<u16>(value);
            remResult_ = mpyResult_;
            break;
        case 0x4204: dividend_ = static_cast<u16>((dividend_ & 0xFF00) | value); break;
        case 0x4205: dividend_ = static_cast<u16>((dividend_ & 0x00FF) | (static_cast<u16>(value) << 8)); break;
        case 0x4206:
            divisor_ = value;
            if (value == 0) {
                quotient_ = 0xFFFF;
                remResult_ = dividend_;
            } else {
                quotient_ = static_cast<u16>(dividend_ / value);
                remResult_ = static_cast<u16>(dividend_ % value);
            }
            break;
        case 0x4207: htime_[0] = value; break;
        case 0x4208: htime_[1] = value; break;
        case 0x4209: vtime_[0] = value; break;
        case 0x420A: vtime_[1] = value; break;
        case 0x420B: runDma(value); break;
        case 0x420C: hdmaen_ = value; break; // HDMA is planned
        case 0x420D: memsel_ = value; break;
        default: break;
        }
        return;
    }
    if (off >= 0x4300 && off < 0x4380) {
        const int ch = (off - 0x4300) >> 4;
        const int reg = off & 0x0F;
        dmaRegs_[ch][reg] = value;
        return;
    }
}

bool SnesMachine::saveScreenshotPpm(const std::string& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f << "P6\n" << framebuffer_.width() << " " << framebuffer_.height() << "\n255\n";
    for (u32 px : framebuffer_.pixels) {
        const char rgb[3] = {static_cast<char>((px >> 16) & 0xFF), static_cast<char>((px >> 8) & 0xFF),
                             static_cast<char>(px & 0xFF)};
        f.write(rgb, 3);
    }
    return static_cast<bool>(f);
}

} // namespace RetroRecomp::snes
