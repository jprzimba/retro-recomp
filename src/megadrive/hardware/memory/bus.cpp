#include "megadrive/hardware/memory/bus.h"
#include "megadrive/hardware/z80/z80.h"
#include "megadrive/hardware/audio/ym2612.h"
#include "megadrive/hardware/audio/psg.h"
#include "common/log.h"
#include "common/paths.h"
#include "megadrive/recompiler/m68k/state.h"
#include <fstream>

namespace RetroRecomp {

u64 Bus::padCyclesNow() const {
    return cpu_ ? cpu_->totalCycles + cpu_->cycles : 0;
}

void Bus::init(Rom* rom) {
    rom_ = rom;
    setupSram();
    reset();
}

void Bus::setupSram() {
    sram_.clear();
    sramMode_ = SramMode::None;
    eepromMode_ = false;
    sramDirty_ = false;
    sramStart_ = sramEnd_ = 0;
    if (!rom_ || !rom_->header.sramPresent) return;
    if (rom_->header.sramType == 0xE8) {
        // Serial EEPROM (16 Ton): 64 words x 16 bits, erased state all
        // 1s. The header start address is the microwire port byte
        // itself ($200001), bit-banged by the guest (see
        // eepromWritePort). Contents share the .srm persistence path.
        eepromMode_ = true;
        sramStart_ = rom_->header.sramStart;
        sramEnd_ = rom_->header.sramEnd;
        sram_.assign(128, 0xFF);
        return;
    }
    switch (rom_->header.sramType) {
    case 0xA0:
    case 0xE0: sramMode_ = SramMode::Word; break;
    case 0xB0:
    case 0xF0: sramMode_ = SramMode::ByteEven; break;
    case 0xB8:
    case 0xF8: sramMode_ = SramMode::ByteOdd; break;
    default: return; // unknown types stay unimplemented
    }
    sramStart_ = rom_->header.sramStart;
    sramEnd_ = rom_->header.sramEnd;
    const u32 cap = sramMode_ == SramMode::Word ? (sramEnd_ - sramStart_ + 1) : ((sramEnd_ - sramStart_) / 2 + 1);
    if (cap == 0 || cap > 0x200000u) {
        sramMode_ = SramMode::None;
        sramStart_ = sramEnd_ = 0;
        return;
    }
    sram_.assign(cap, 0);
}

std::optional<u8> Bus::sramReadByte(u32 addr) const {
    if (sramMode_ == SramMode::None || addr < sramStart_ || addr > sramEnd_) return std::nullopt;
    switch (sramMode_) {
    case SramMode::Word: {
        const u32 idx = addr - sramStart_;
        if (idx < sram_.size()) return sram_[idx];
        return std::nullopt;
    }
    case SramMode::ByteOdd:
        if ((addr & 1) == 0) return std::nullopt;
        break;
    case SramMode::ByteEven:
        if ((addr & 1) != 0) return std::nullopt;
        break;
    case SramMode::None:
        return std::nullopt;
    }
    const u32 idx = (addr - sramStart_) >> 1;
    if (idx < sram_.size()) return sram_[idx];
    return std::nullopt;
}

bool Bus::sramWriteByte(u32 addr, u8 value) {
    const auto slot = sramReadByte(addr);
    if (!slot) return false;
    const u32 idx = sramMode_ == SramMode::Word ? (addr - sramStart_) : ((addr - sramStart_) >> 1);
    sram_[idx] = value;
    sramDirty_ = true;
    return true;
}

bool Bus::sramOverlaps(u32 addr, u32 size) const {
    return sramMode_ != SramMode::None && addr <= sramEnd_ && addr + size - 1 >= sramStart_;
}

bool Bus::loadSramFile(const std::string& path) {
    if (sram_.empty()) return false;
    std::ifstream f(toWide(path), std::ios::binary);
    if (!f) return false;
    f.read(reinterpret_cast<char*>(sram_.data()), static_cast<std::streamsize>(sram_.size()));
    sramDirty_ = false;
    return true;
}

bool Bus::saveSramFile(const std::string& path) {
    if (sram_.empty()) return false;
    std::ofstream f(toWide(path), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(sram_.data()), static_cast<std::streamsize>(sram_.size()));
    if (!f) return false;
    sramDirty_ = false;
    return true;
}

u16 Bus::eepromWord(u32 addr) const {
    const u32 off = (addr & 0x3F) * 2;
    if (off + 1 >= sram_.size()) return 0xFFFF;
    return static_cast<u16>((sram_[off] << 8) | sram_[off + 1]);
}

u8 Bus::eepromReadPort() {
    switch (eepromState_) {
    case EepromState::Ready:
        eepromReadyRead_ = true;
        return static_cast<u8>(eepromWriteOp_ ? 0x00 : ((eepromWord(eepromAddr_) >> 15) & 1) << 1);
    case EepromState::DataOut: {
        if (eepromPrevSk_) eepromSampled_ = true;
        const int bit = eepromBitPos_ < 16 ? static_cast<int>((eepromWord(eepromAddr_) >> (15 - eepromBitPos_)) & 1) : 1;
        return static_cast<u8>((bit << 1) | bit);
    }
    default:
        return 0xFF; // idle/command: DO tri-stated (open bus)
    }
}

void Bus::eepromWritePort(u8 value) {
    const bool sk = (value & 0x02) != 0;
    const bool di = (value & 0x01) != 0;
    const bool rising = !eepromPrevSk_ && sk;
    const bool falling = eepromPrevSk_ && !sk;
    switch (eepromState_) {
    case EepromState::Idle:
        // Start condition: DI falls while SK is high (guest preamble
        // writes 03, 02, 00 at the head of every transfer).
        if (eepromPrevSk_ && sk && eepromPrevDi_ && !di) {
            eepromState_ = EepromState::Command;
            eepromCmdShift_ = 0;
            eepromCmdBits_ = 0;
        }
        break;
    case EepromState::Command:
        if (rising) {
            eepromCmdShift_ = (eepromCmdShift_ << 1) | (di ? 1u : 0u);
            if (++eepromCmdBits_ == 8) {
                eepromAddr_ = (eepromCmdShift_ >> 2) & 0x3F;
                eepromWriteOp_ = (eepromCmdShift_ & 0x03) == 0;
                eepromReadyRead_ = false;
                eepromBitPos_ = 0;
                eepromSampled_ = false;
                eepromShiftReg_ = 0;
                eepromInBits_ = 0;
                eepromState_ = EepromState::Ready;
            }
        }
        break;
    case EepromState::Ready:
        // The guest confirms readiness by reading bit0 (0 = ready),
        // then lowers SK to enter the data phase.
        if (falling && eepromReadyRead_)
            eepromState_ = eepromWriteOp_ ? EepromState::DataIn : EepromState::DataOut;
        break;
    case EepromState::DataOut:
        // Advance only when the guest actually sampled the bit while
        // SK was high; this absorbs the inter-byte toggle pulse
        // (00,02,00 with DI=0) that the guest does not sample.
        if (falling && eepromSampled_) {
            eepromSampled_ = false;
            if (++eepromBitPos_ >= 16) eepromState_ = EepromState::Idle;
        }
        break;
    case EepromState::DataIn:
        if (rising) {
            eepromShiftReg_ = (eepromShiftReg_ << 1) | (di ? 1u : 0u);
            if (++eepromInBits_ == 32) {
                const u32 evenAddr = eepromAddr_ & ~1u;
                const auto storeWord = [this](u32 wordAddr, u16 v) {
                    const u32 off = (wordAddr & 0x3F) * 2;
                    if (off + 1 < sram_.size()) {
                        sram_[off] = static_cast<u8>(v >> 8);
                        sram_[off + 1] = static_cast<u8>(v);
                    }
                };
                storeWord(evenAddr, static_cast<u16>(eepromShiftReg_ >> 16));
                storeWord(evenAddr | 1u, static_cast<u16>(eepromShiftReg_));
                sramDirty_ = true;
                eepromState_ = EepromState::Idle;
            }
        }
        break;
    }
    eepromPrevSk_ = sk;
    eepromPrevDi_ = di;
}

void Bus::reset() {
    eepromState_ = EepromState::Idle;
    eepromPrevSk_ = true;
    eepromPrevDi_ = true;
    eepromCmdShift_ = 0;
    eepromCmdBits_ = 0;
    eepromAddr_ = 0;
    eepromWriteOp_ = false;
    eepromReadyRead_ = false;
    eepromBitPos_ = 0;
    eepromSampled_ = false;
    eepromShiftReg_ = 0;
    eepromInBits_ = 0;
    // ROM banking exists only on images larger than the 4 MiB window
    // (Super Street Fighter II, 5 MiB): windows 1-7 start identity-mapped.
    romBanking_ = rom_ && rom_->size() > 0x400000u;
    romBanks_ = { 0, 1, 2, 3, 4, 5, 6, 7 };
    workRam_.fill(0);
    z80Ram_.fill(0);
    z80BankAddr_ = 0;
    z80RamWrites_ = 0;
    vdp_.reset(rom_ && rom_->header.pal);
    vdp_.setBus(this);
    pads_.reset();
    z80BusRequested_ = false;
    z80BusGranted_ = false;
    z80ResetReleased_ = false;
    if (z80_) {
        z80_->reset();
    }
    z80Accesses_ = 0;
    ioWrites_ = 0;
}

bool Bus::writeBankRegister(u32 addr, u8 value) {
    if (!romBanking_) return false;
    if (addr < 0xA130F3 || addr > 0xA130FF || (addr & 1) == 0) return false;
    const u32 window = (addr - 0xA130F1) / 2; // $A130F3 -> window 1 ... $A130FF -> window 7
    romBanks_[window] = static_cast<u8>(value & 0x0F);
    return true;
}

u8 Bus::romByte(u32 addr) const {
    if (!rom_ || rom_->data.empty()) return 0xFF;
    u32 size = static_cast<u32>(rom_->data.size());
    if (romBanking_) {
        // Window 0 is fixed to bank 0; windows 1-7 translate through
        // the bank registers (see Super Street Fighter II, defect 42).
        const u32 window = addr >> 19;
        if (window >= 1 && window < 8) {
            const u32 phys = static_cast<u32>(romBanks_[window]) * 0x80000u + (addr & 0x7FFFFu);
            return phys < size ? rom_->data[phys] : 0xFF;
        }
        return addr < size ? rom_->data[addr] : 0xFF;
    }
    if (addr < size) return rom_->data[addr];
    // Small cartridges mirror across the 4 MB ROM window (their ROM
    // chips leave the high address lines unconnected). At 2 MB and
    // above $200000+ is the lock-on lower-slot window instead: with no
    // lower cartridge it reads open bus, not a mirror of the upper ROM.
    // Sonic & Knuckles' boot relies on this: it compares the long at
    // $200100 against "SEGA" to detect a locked-on cartridge; mirroring
    // its own header there sends it down the lock-on path and it shows
    // the "NO WAY!" screen instead of booting standalone.
    if (size >= 0x200000u) return 0xFF;
    if ((size & (size - 1)) == 0) return rom_->data[addr & (size - 1)];
    return 0xFF;
}

u8 Bus::read8(u32 addr) {
    addr &= 0xFFFFFF;
    if (addr < 0x400000) {
        if (eepromMode_ && addr == sramStart_) return eepromReadPort();
        if (const auto sv = sramReadByte(addr)) {
            if (accessHook) accessHook(addr, false, *sv);
            return *sv;
        }
        u8 v = romByte(addr);
        if (accessHook) accessHook(addr, false, v);
        return v;
    }
    if (addr >= 0xA00000 && addr < 0xA02000) return z80Ram_[addr & 0x1FFF];
    if (addr >= 0xA04000 && addr < 0xA04004) {
        if (ym_) return ym_->read(static_cast<u32>(addr) & 3);
        return 0xFF;
    }
    if (addr >= 0xA10000 && addr < 0xA14000) return readIo(addr);
    if (addr >= 0xC00000 && addr < 0xC00010) {
        // The VDP ports decode as three 4-byte groups (data, control,
        // H/V counter); within a group the even address is the high
        // byte lane and the odd address the low lane of the same
        // 16-bit port register. Dispatching on even addresses only
        // (the previous model) returned 0 for odd-lane reads such as
        // the status low byte at $C00005, which Mortal Kombat II's
        // boot palette-sync loop polls forever (BTST #3,1(A6)).
        switch (addr & 0x0C) {
        case 0x00: {
            u16 w = vdp_.readData();
            return (addr & 1) ? static_cast<u8>(w) : static_cast<u8>(w >> 8);
        }
        case 0x04: {
            u16 w = vdp_.readControl();
            return (addr & 1) ? static_cast<u8>(w) : static_cast<u8>(w >> 8);
        }
        case 0x08: {
            u16 hv = vdp_.readHV();
            return (addr & 1) ? static_cast<u8>(hv) : static_cast<u8>(hv >> 8);
        }
        default: return 0;
        }
    }
    if (addr >= 0xE00000) return workRam_[addr & 0xFFFF];
    return 0xFF;
}

u16 Bus::read16(u32 addr) {
    addr &= 0xFFFFFF;
    if (addr < 0x400000) {
        // SRAM window: compose from the byte lanes (the non-SRAM lane
        // still reads the ROM, matching the byte-lane wiring).
        if (sramOverlaps(addr, 2))
            return static_cast<u16>((read8(addr) << 8) | read8(addr + 1));
        u16 v = static_cast<u16>((romByte(addr) << 8) | romByte(addr + 1));
        if (accessHook) accessHook(addr, false, v);
        return v;
    }
    if (addr >= 0xA00000 && addr < 0xA02000) {
        u32 a = addr & 0x1FFE;
        return static_cast<u16>((z80Ram_[a] << 8) | z80Ram_[a + 1]);
    }
    if (addr >= 0xC00000 && addr < 0xC00010) {
        switch (addr & 0x0F) {
        case 0x00: return vdp_.readData();
        case 0x04: return vdp_.readControl();
        case 0x08: return vdp_.readHV();
        default: return 0;
        }
    }
    if (addr >= 0xE00000) {
        u32 a = addr & 0xFFFF;
        return static_cast<u16>((workRam_[a] << 8) | workRam_[(a + 1) & 0xFFFF]);
    }
    return static_cast<u16>(read8(addr) << 8 | read8(addr + 1));
}

u32 Bus::read32(u32 addr) {
    return (static_cast<u32>(read16(addr)) << 16) | read16(addr + 2);
}

void Bus::write8(u32 addr, u8 value) {
    addr &= 0xFFFFFF;
    if (addr < 0x400000) {
        if (eepromMode_ && addr == sramStart_) {
            if (accessHook) accessHook(addr, true, value);
            eepromWritePort(value);
            return;
        }
        sramWriteByte(addr, value); // ROM stays read-only outside the SRAM lanes
        return;
    }
    if (addr >= 0xA00000 && addr < 0xA04000) {
        z80Ram_[addr & 0x1FFF] = value;
        ++z80RamWrites_;
        return;
    }
    if (addr >= 0xA04000 && addr < 0xA04004) {
        if (ym_) ym_->write(static_cast<u32>(addr) & 3, value);
        return;
    }
    if (writeBankRegister(addr, value)) return;
    if (addr >= 0xA10000 && addr < 0xA14000) {
        writeIo(addr, value);
        return;
    }
    if (addr >= 0xC00000 && addr < 0xC00010) {
        switch (addr & 0x0C) {
        case 0x00: {
            // Byte writes to the VDP data port perform a read-modify-write of
            // the addressed word and then advance the address. Reading the
            // port to "preserve the other byte" would advance the address a
            // second time and corrupt the stream. Both lanes of the data
            // group ($C00000-$C00003) are valid byte lanes.
            if (accessHook) accessHook(addr, true, value);
            vdp_.writeDataByte(value, (addr & 1) != 0);
            return;
        }
        case 0x04:
            // Control port byte lanes: an even address drives the high
            // byte (D8-D15), an odd address the low byte (D0-D7) of the
            // 16-bit control word.
            if (accessHook) accessHook(addr, true, value);
            vdp_.writeControl(static_cast<u16>((addr & 1) ? value : (value << 8)));
            return;
        case 0x11:
            if (psg_) psg_->write(value);
            return;
        default: return;
        }
    }
    if (addr >= 0xE00000) {
        workRam_[addr & 0xFFFF] = value;
        if (accessHook) accessHook(0xFF0000 | (addr & 0xFFFF), true, value);
        return;
    }
    if (addr >= 0xA06000 && addr <= 0xA06001) {
        // Z80 bank address shift register: nine writes shift in address bits
        // A15..A23 (LSB first), forming a 32 KB aligned 68k base.
        z80BankAddr_ = ((z80BankAddr_ >> 1) | ((value & 1u) << 23)) & 0xFF8000u;
        return;
    }
}

void Bus::write16(u32 addr, u16 value) {
    addr &= 0xFFFFFF;
    if (addr < 0x400000) {
        if (sramOverlaps(addr, 2)) {
            write8(addr, static_cast<u8>(value >> 8));
            write8(addr + 1, static_cast<u8>(value));
        }
        return;
    }
    if (addr >= 0xA00000 && addr < 0xA04000) {
        u32 a = addr & 0x1FFE;
        z80Ram_[a] = static_cast<u8>(value >> 8);
        z80Ram_[a + 1] = static_cast<u8>(value);
        z80RamWrites_ += 2;
        return;
    }
    if (addr >= 0xC00000 && addr < 0xC00010) {
        switch (addr & 0x0F) {
        case 0x00:
        case 0x02:
            if (accessHook) accessHook(addr, true, value);
            vdp_.writeData(value);
            return;
        case 0x04:
        case 0x06:
            if (accessHook) accessHook(addr, true, value);
            vdp_.writeControl(value);
            return;
        case 0x08:
        case 0x0A: return; // HV counter is read-only
        case 0x10:
            if (psg_) {
                psg_->write(static_cast<u8>(value >> 8));
                psg_->write(static_cast<u8>(value));
            }
            return;
        default: return;
        }
    }
    if (addr >= 0xE00000) {
        u32 a = addr & 0xFFFF;
        workRam_[a] = static_cast<u8>(value >> 8);
        workRam_[(a + 1) & 0xFFFF] = static_cast<u8>(value);
        if (accessHook) accessHook(0xFF0000 | a, true, value);
        return;
    }
    write8(addr, static_cast<u8>(value >> 8));
    write8(addr + 1, static_cast<u8>(value));
}

void Bus::write32(u32 addr, u32 value) {
    write16(addr, static_cast<u16>(value >> 16));
    write16(addr + 2, static_cast<u16>(value));
}

u8 Bus::readIo(u32 addr) {
    // Bus/reset registers first: their low address bits would otherwise
    // alias the version register at $A10001 and the controller ports.
    if (addr >= 0xA11100 && addr < 0xA11200) {
        // Bit 8 (high-byte bit 0) reads 0 once the bus is granted to the
        // 68k and 1 while the Z80 owns it. Returning a constant 0 here (the
        // old model) broke drivers that test the steady state: 3 Ninjas
        // Kick Back's H-Interrupt handler only runs its sound update when
        // the bit reads 1, so with a hardwired 0 it spun forever and sound
        // commands never completed. NOTE: Super Off Road and Shadow of
        // the Beast poll for nonzero immediately after requesting the bus
        // and hang on this polarity (their request/grant handshake needs
        // a delayed-grant model); flipping the polarity breaks Beast's
        // earlier boot path, so the conflict is documented as a known
        // issue rather than guessed at here.
        return (addr & 1) == 0 ? (z80BusGranted_ ? 0x00 : 0x01) : 0x00;
    }
    if (addr >= 0xA11200 && addr < 0xA11300) {
        return (addr & 1) == 0 ? (z80ResetReleased_ ? 0x01 : 0x00) : 0x00;
    }
    switch (addr & 0x1F) {
    case 0x01: {
        static int envVersion = -1;
        if (envVersion < 0) {
            const char* env = std::getenv("MD_VERSION");
            envVersion = env ? static_cast<int>(std::strtol(env, nullptr, 0)) : -2;
        }
        return static_cast<u8>(envVersion >= 0 ? envVersion : version_);
    }
    case 0x03: return pads_.readData(0, padCyclesNow());
    case 0x05: return pads_.readData(1, padCyclesNow());
    case 0x07: return pads_.readData(2, padCyclesNow());
    case 0x09: return pads_.readControl(0);
    case 0x0B: return pads_.readControl(1);
    case 0x0D: return pads_.readControl(2);
    default: break;
    }
    // Even IO lanes (no register) read 0, matching reference-emulator
    // IO behaviour: sample boot code (16-Bit Rhythm Land) tests
    // $A10008/$A1000C as longs and takes its setup path only when
    // they read zero; $FF here forced the wrong path and derailed.
    return 0x00;
}

void Bus::writeIo(u32 addr, u8 value) {
    ++ioWrites_;
    // Bus/reset registers first (see readIo): their low bits must not
    // alias the controller port writes below.
    if (addr >= 0xA11100 && addr < 0xA11200) {
        // Only the high byte (bit 8 of the word register) controls the request.
        if ((addr & 1) == 0) {
            z80BusRequested_ = (value & 1) != 0;
            z80BusGranted_ = z80BusRequested_;
        }
        return;
    }
    if (addr >= 0xA11200 && addr < 0xA11300) {
        if ((addr & 1) == 0) {
            bool released = (value & 1) != 0;
            if (!released) {
                z80ResetReleased_ = false;
                if (z80_) z80_->reset();
            } else if (!z80ResetReleased_) {
                z80ResetReleased_ = true;
                if (z80_) z80_->reset(); // execution starts at 0x0000 when reset is released
            }
        }
        return;
    }
    switch (addr & 0x1F) {
    case 0x03: pads_.writeData(0, value, padCyclesNow()); return;
    case 0x05: pads_.writeData(1, value, padCyclesNow()); return;
    case 0x07: pads_.writeData(2, value, padCyclesNow()); return;
    case 0x09: pads_.writeControl(0, value); return;
    case 0x0B: pads_.writeControl(1, value); return;
    case 0x0D: pads_.writeControl(2, value); return;
    default: break;
    }
}

void Bus::requestZ80Bus(bool request) {
    z80BusRequested_ = request;
    z80BusGranted_ = request;
}
void Bus::setZ80Reset(bool released) { z80ResetReleased_ = released; }

u8 Bus::z80Read(u16 addr) {
    ++z80Accesses_;
    if (addr < 0x4000) return z80Ram_[addr & 0x1FFF]; // 0000-1FFF RAM + mirror
    if (addr < 0x6000) return ym_ ? ym_->read(addr & 3) : 0xFF;
    if (addr >= 0x8000) {
        // Banked 68k address space: 32 KB window selected by the shift register.
        return read8(z80BankAddr_ + (addr - 0x8000));
    }
    return 0xFF;
}

void Bus::z80Write(u16 addr, u8 value) {
    ++z80Accesses_;
    if (addr < 0x2000) {
        z80Ram_[addr] = value;
        return;
    }
    if (addr >= 0x6000 && addr <= 0x60FF) {
        z80BankAddr_ = ((z80BankAddr_ >> 1) | ((value & 1u) << 23)) & 0xFF8000u;
        return;
    }
    if (addr >= 0x8000) {
        write8(z80BankAddr_ + (addr - 0x8000), value);
        return;
    }
    if (addr >= 0x4000 && addr < 0x6000) {
        if (ym_) ym_->write(addr & 3, value);
        return;
    }
    if (addr == 0x7F11) {
        if (psg_) psg_->write(value);
        return;
    }
}

void Bus::z80Out(u16 port, u8 value) {
    ++z80Accesses_;
    ++z80OutPorts_[port & 0xFF];
    if ((port & 0xFF) < 4) {
        if (ym_) ym_->write(port & 3, value);
    } else if ((port & 0xFF) == 0x7F) {
        if (psg_) psg_->write(value);
    }
}

u8 Bus::z80In(u16 port) {
    ++z80Accesses_;
    ++z80InPorts_[port & 0xFF];
    if ((port & 0xFF) < 4) return ym_ ? ym_->read(port & 3) : 0xFF;
    return 0xFF;
}

} // namespace RetroRecomp
