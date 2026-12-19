#pragma once
#include "megadrive/rom.h"
#include "megadrive/hardware/controllers/controllers.h"
#include "megadrive/hardware/vdp/vdp.h"
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace RetroRecomp {
class Z80;
class Ym2612;
class Psg;
struct M68KState;

// Mega Drive bus. Address decoding follows the standard Model 1/2 map.
// All 68k accesses are big-endian at the emulated level; helpers return values
// in native integer form.
class Bus {
public:
    void init(Rom* rom);
    void reset();

    u8 read8(u32 addr);
    u16 read16(u32 addr);
    u32 read32(u32 addr);
    void write8(u32 addr, u8 value);
    void write16(u32 addr, u16 value);
    void write32(u32 addr, u32 value);

    u16 read16Dma(u32 addr) { return read16(addr); }

    u8* ram() { return workRam_.data(); }
    u32 ramSize() const { return static_cast<u32>(workRam_.size()); }
    u32 ramMask() const { return static_cast<u32>(workRam_.size() - 1); }
    u8* z80Ram() { return z80Ram_.data(); }
    u32 z80RamSize() const { return static_cast<u32>(z80Ram_.size()); }

    // Battery-backed SRAM declared in the ROM header ("RA" at $1B0). The
    // buffer persists across soft resets; hosts load/save it as a .srm
    // file (see GameHost). Access modes by header type byte: word
    // ($A0/$E0), byte-even ($B0/$F0, data byte on the D8-D15 lane) and
    // byte-odd ($B8/$F8, data byte on the D0-D7 lane); in the byte modes
    // the opposite lane still reads the ROM inside the window.
    bool sramPresent() const { return !sram_.empty(); }
    bool sramDirty() const { return sramDirty_; }
    bool loadSramFile(const std::string& path);
    bool saveSramFile(const std::string& path);

    // Serial EEPROM (header type $E8, 93C46-class part behind the
    // cartridge ASIC framing): 64 words x 16 bits bit-banged through
    // the single port byte at the header start address ($200001 for
    // 16 Ton): bit1 = SK clock, bit0 = DI on writes; bit1 = DO and
    // bit0 = ready on reads. Contents persist like battery SRAM
    // (the sram_ buffer holds the 128 EEPROM bytes).
    bool eepromPresent() const { return eepromMode_; }

    // Cartridge bankswitching for ROMs larger than the 4 MiB window
    // (Super Street Fighter II): 512 KB windows 1-7 of the window are
    // mapped through bank registers at $A130F3-$A130FF (odd byte
    // writes), window 0 is fixed to bank 0. Present only when the ROM
    // image actually exceeds 4 MiB.
    bool romBanking() const { return romBanking_; }

    Vdp& vdp() { return vdp_; }
    Controllers& controllers() { return pads_; }
    Rom* rom() { return rom_; }
    void setZ80(Z80* z) { z80_ = z; }
    Z80* z80() { return z80_; }
    void setYm2612(Ym2612* y) { ym_ = y; }
    Ym2612* ym2612() { return ym_; }
    void setPsg(Psg* p) { psg_ = p; }
    Psg* psg() { return psg_; }

    bool z80BusRequested() const { return z80BusRequested_; }
    // The grant follows the request without a slice delay in this model:
    // the emulation interleaves the CPUs per scanline, so delaying the
    // grant to the next Z80 slice would starve the Z80 whenever a driver
    // polls the bus in a tight acquire/release loop (3 Ninjas Kick Back's
    // $1D8C0E command wait). The status bit still reads "not granted"
    // whenever the bus is free, which is what those drivers test for.
    bool z80BusGranted() const { return z80BusGranted_; }
    void requestZ80Bus(bool request);
    bool z80ResetReleased() const { return z80ResetReleased_; }
    void setZ80Reset(bool released);
    void setVersion(u8 version) { version_ = version; }
    u8 version() const { return version_; }

    // Z80 address space.
    u8 z80Read(u16 addr);
    void z80Write(u16 addr, u8 value);
    void z80Out(u16 port, u8 value);
    u8 z80In(u16 port);

    u64 z80Accesses() const { return z80Accesses_; }
    const std::array<u32, 0x100>& z80OutPorts() const { return z80OutPorts_; }
    const std::array<u32, 0x100>& z80InPorts() const { return z80InPorts_; }
    u64 ioWrites() const { return ioWrites_; }
    u64 z80RamWrites() const { return z80RamWrites_; }
    u32 z80Bank() const { return z80BankAddr_; }

    // Optional hook for tracing unusual accesses.
    std::function<void(u32, bool, u32)> accessHook;
    void setCpuState(M68KState* s) { cpu_ = s; }
    M68KState* cpuState() { return cpu_; }

private:
    enum class SramMode { None,
                          Word,
                          ByteEven,
                          ByteOdd };
    u8 romByte(u32 addr) const;
    // Current 68000 cycle count for the pad TH timeout (0 without a CPU).
    [[nodiscard]] u64 padCyclesNow() const;
    u8 readIo(u32 addr);
    void setupSram();
    [[nodiscard]] std::optional<u8> sramReadByte(u32 addr) const;
    bool sramWriteByte(u32 addr, u8 value);
    bool sramOverlaps(u32 addr, u32 size) const;
    bool writeBankRegister(u32 addr, u8 value);
    void writeIo(u32 addr, u8 value);
    enum class EepromState { Idle,
                             Command,
                             Ready,
                             DataOut,
                             DataIn };
    [[nodiscard]] u16 eepromWord(u32 addr) const;
    u8 eepromReadPort();
    void eepromWritePort(u8 value);

    Rom* rom_ = nullptr;
    Vdp vdp_;
    Controllers pads_;
    Z80* z80_ = nullptr;
    Ym2612* ym_ = nullptr;
    Psg* psg_ = nullptr;
    std::array<u8, 0x10000> workRam_{};
    std::array<u8, 0x2000> z80Ram_{};
    std::vector<u8> sram_;
    u32 sramStart_ = 0, sramEnd_ = 0;
    SramMode sramMode_ = SramMode::None;
    bool sramDirty_ = false;
    bool romBanking_ = false;
    std::array<u8, 8> romBanks_{ 0, 1, 2, 3, 4, 5, 6, 7 }; // window -> file bank
    bool eepromMode_ = false;
    EepromState eepromState_ = EepromState::Idle;
    bool eepromPrevSk_ = true;
    bool eepromPrevDi_ = true;
    u32 eepromCmdShift_ = 0;
    int eepromCmdBits_ = 0;
    u32 eepromAddr_ = 0;
    bool eepromWriteOp_ = false;
    bool eepromReadyRead_ = false;
    u32 eepromBitPos_ = 0; // data-out bit position 0..16
    bool eepromSampled_ = false;
    u32 eepromShiftReg_ = 0; // data-in shift accumulator
    int eepromInBits_ = 0;
    u64 z80RamWrites_ = 0;
    u32 z80BankAddr_ = 0; // 24-bit base of the Z80 $8000-$FFFF window
    bool z80BusRequested_ = false;
    bool z80BusGranted_ = false;
    bool z80ResetReleased_ = true;
    u8 version_ = 0x80;
    u64 z80Accesses_ = 0;
    std::array<u32, 0x100> z80OutPorts_{};
    std::array<u32, 0x100> z80InPorts_{};
    u64 ioWrites_ = 0;
    M68KState* cpu_ = nullptr;
};

} // namespace RetroRecomp
