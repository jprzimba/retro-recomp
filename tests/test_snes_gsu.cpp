#include "test_framework.h"
#include "core/snes/bus.h"
#include "core/snes/machine.h"
#include <algorithm>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {
SnesRom makeSuperFxRom(std::vector<u8> data, u8 cartType = 0x15) {
    SnesRom rom;
    rom.data = std::move(data);
    rom.info.mapMode = SnesMapMode::LoRom;
    rom.info.cartType = cartType;
    rom.info.valid = true;
    return rom;
}

u16 gsuWord(const SnesGsu& gsu, int reg) {
    return static_cast<u16>(gsu.registerByte(static_cast<u16>(reg * 2)) |
                            (static_cast<u16>(gsu.registerByte(static_cast<u16>(reg * 2 + 1))) << 8));
}

void startGsu(SnesGsu& gsu, u16 pc, u8 scmr = 0x08) {
    gsu.writeRegister(0x34, 0x00); // PBR
    gsu.writeRegister(0x3A, scmr);
    gsu.writeRegister(0x1E, static_cast<u8>(pc & 0xFF));
    gsu.writeRegister(0x1F, static_cast<u8>(pc >> 8));
}
} // namespace

TEST(snes_gsu_bus_windows_and_registers) {
    std::vector<u8> data(0x20000);
    for (u32 i = 0; i < data.size(); ++i) {
        data[i] = static_cast<u8>((i * 13u + (i >> 8)) & 0xFFu);
    }
    const u8 romLow = data[0x1234];
    const u8 romHigh = data[0x11234];
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeSuperFxRom(std::move(data))));
    EXPECT_TRUE(machine.superFxEnabled());
    SnesBus& bus = machine.bus();

    // CPU-visible GSU register window at $3000-$32FF, including write masks
    // (PBR/ROMBR clear bit7) and starting the GSU on the R15 high write.
    bus.write(0x003034, 0xFF);
    EXPECT_EQ(bus.read(0x003034), static_cast<u8>(0x7F));
    bus.write(0x003036, 0xFF);
    EXPECT_EQ(bus.read(0x003036), static_cast<u8>(0x7F));
    bus.write(0x00303A, 0x08);
    bus.write(0x00301E, 0x00);
    bus.write(0x00301F, 0x01);
    EXPECT_TRUE(machine.gsu().running());
    EXPECT_TRUE((bus.read(0x003030) & 0x20) != 0);
    bus.write(0x003030, 0x00);
    EXPECT_TRUE(!machine.gsu().running());

    // Shared 128 KiB GSU RAM windows: system bank $00:6000-$7FFF, CPU banks
    // $70/$71, and the GSU-side bank mapping (with $72/$73 mirroring).
    bus.write(0x700000, 0xAA);
    bus.write(0x710000, 0xBB);
    EXPECT_EQ(bus.gsuRamRead(0x00000), static_cast<u8>(0xAA));
    EXPECT_EQ(bus.gsuRamRead(0x10000), static_cast<u8>(0xBB));
    EXPECT_EQ(bus.read(0x700000), static_cast<u8>(0xAA));
    EXPECT_EQ(bus.read(0x710000), static_cast<u8>(0xBB));
    bus.write(0x006123, 0xCC);
    EXPECT_EQ(bus.read(0x006123), static_cast<u8>(0xCC));
    EXPECT_EQ(bus.gsuRamRead(0x00123), static_cast<u8>(0xCC));
    EXPECT_EQ(bus.gsuRead(0x700123), static_cast<u8>(0xCC));
    EXPECT_EQ(bus.gsuRead((0x72u << 16) | 0x0000u), static_cast<u8>(0xAA));
    EXPECT_EQ(bus.gsuRead((0x73u << 16) | 0x0000u), static_cast<u8>(0xBB));
    bus.gsuWrite((0x71u << 16) | 0xFFFFu, 0xDD);
    EXPECT_EQ(bus.read(0x71FFFF), static_cast<u8>(0xDD));

    // GSU-2 linear ROM windows: CPU $40-$5F and GSU-side bank mapping.
    EXPECT_EQ(bus.read(0x401234), romLow);
    EXPECT_EQ(bus.read(0x411234), romHigh);
    EXPECT_EQ(bus.gsuRead(0x001234), romLow);
    EXPECT_EQ(bus.gsuRead(0x411234), romHigh);
}

TEST(snes_gsu_program_arithmetic_memory_stop_and_irq) {
    // GSU program at bank 0 offset $0100: IWT/IBT, TO/FROM, ADD carry/zero,
    // signed MODE/MULT immediate, SMS word store, LMS word load, STOP IRQ.
    std::vector<u8> data(0x20000, 0);
    const u8 program[] = {
        0xF0, 0x34, 0x12,             // IWT R0,#$1234
        0xF1, 0x05, 0x00,             // IWT R1,#$0005
        0x12,                         // TO R2
        0xB0,                         // FROM R0
        0x51,                         // ADD R1        -> R2 = $1239
        0x13,                         // TO R3
        0xB1,                         // FROM R1
        0x3E, 0x85,                   // ALT2; MULT #5 -> R3 = $0019
        0xF4, 0xFF, 0xFF,             // IWT R4,#$FFFF
        0xA5, 0x01,                   // IBT R5,#$01
        0x16,                         // TO R6
        0xB4,                         // FROM R4
        0x55,                         // ADD R5        -> R6 = 0, Z=1, CY=1
        0x3E, 0xA0, 0x20,             // ALT2; SMS R0  -> RAM[$40] = $34/$12
        0x3D, 0xA7, 0x20,             // ALT1; LMS R7  -> R7 = $1234
        0x00,                         // STOP
    };
    std::copy(std::begin(program), std::end(program), data.begin() + 0x100);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeSuperFxRom(std::move(data))));
    SnesGsu& gsu = machine.gsu();
    startGsu(gsu, 0x100);
    gsu.runBudget(100000);

    EXPECT_EQ(gsuWord(gsu, 0), static_cast<u16>(0x1234));
    EXPECT_EQ(gsuWord(gsu, 1), static_cast<u16>(0x0005));
    EXPECT_EQ(gsuWord(gsu, 2), static_cast<u16>(0x1239));
    EXPECT_EQ(gsuWord(gsu, 3), static_cast<u16>(0x0019));
    EXPECT_EQ(gsuWord(gsu, 4), static_cast<u16>(0xFFFF));
    EXPECT_EQ(gsuWord(gsu, 5), static_cast<u16>(0x0001));
    EXPECT_EQ(gsuWord(gsu, 6), static_cast<u16>(0x0000));
    EXPECT_EQ(gsuWord(gsu, 7), static_cast<u16>(0x1234));
    EXPECT_EQ(machine.bus().gsuRamRead(0x40), static_cast<u8>(0x34));
    EXPECT_EQ(machine.bus().gsuRamRead(0x41), static_cast<u8>(0x12));

    // STOP clears G, latches Z/CY from the ADD, and raises the GSU IRQ flag.
    const u8 sfrLo = gsu.registerByte(0x30);
    EXPECT_EQ(sfrLo & 0x20, 0); // G clear
    EXPECT_EQ(sfrLo & 0x02, 0x02); // Z
    EXPECT_EQ(sfrLo & 0x04, 0x04); // CY
    EXPECT_EQ(gsu.registerByte(0x31) & 0x80, 0x80); // IRQ flag
    EXPECT_TRUE(gsu.irqPending());
    EXPECT_EQ(gsu.readRegister(0x31), static_cast<u8>(0x80));
    EXPECT_TRUE(!gsu.irqPending());
    EXPECT_EQ(gsu.registerByte(0x31) & 0x80, 0);
}

TEST(snes_gsu_plot_and_rpix_roundtrip) {
    std::vector<u8> data(0x20000, 0);
    const u8 program[] = {
        0xF0, 0x01, 0x00, // IWT R0,#$0001 (colour index 1)
        0xF1, 0x00, 0x00, // IWT R1,#$0000 (x)
        0xF2, 0x00, 0x00, // IWT R2,#$0000 (y)
        0xB0,             // FROM R0
        0x4E,             // COLOR
        0x4C,             // PLOT at (0,0), R1++
        0xF1, 0x00, 0x00, // IWT R1,#$0000
        0x13,             // TO R3
        0x3D, 0x4C,       // ALT1; RPIX at (0,0) -> R3
        0x00,             // STOP
    };
    std::copy(std::begin(program), std::end(program), data.begin() + 0x200);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeSuperFxRom(std::move(data))));
    SnesGsu& gsu = machine.gsu();
    gsu.writeRegister(0x38, 0x00); // SCBR: screen base 0
    startGsu(gsu, 0x200, 0x08);    // mode 0, 128-line screen, ROM program
    gsu.runBudget(100000);

    EXPECT_EQ(machine.bus().gsuRamRead(0x0000), static_cast<u8>(0x80));
    EXPECT_EQ(machine.bus().gsuRamRead(0x0001), static_cast<u8>(0x00));
    EXPECT_EQ(gsuWord(gsu, 0), static_cast<u16>(0x0001));
    EXPECT_EQ(gsuWord(gsu, 1), static_cast<u16>(0x0000));
    EXPECT_EQ(gsuWord(gsu, 2), static_cast<u16>(0x0000));
    EXPECT_EQ(gsuWord(gsu, 3), static_cast<u16>(0x0001));
}

TEST(snes_gsu_irq_reaches_cpu_irq_vector) {
    // CPU program starts a GSU program that immediately STOPS (raising the
    // GSU IRQ); the CPU IRQ handler acknowledges by reading the upper SFR.
    std::vector<u8> data(0x8000, 0);
    data[0x100] = 0x00; // GSU STOP
    const u8 code[] = {
        0x78, 0x18, 0xFB,             // SEI; CLC; XCE (native mode)
        0xC2, 0x30,                   // REP #$30
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x08, 0x8D, 0x3A, 0x30, // SCMR = $08 (ROM program)
        0xA9, 0x00, 0x8D, 0x34, 0x30, // PBR = 0
        0xA9, 0x00, 0x8D, 0x1E, 0x30, // R15L = 0
        0xA9, 0x01, 0x8D, 0x1F, 0x30, // R15H = 1 (start GSU at $0100)
        0x58,                         // CLI
        0x80, 0xFE,                   // BRA $
    };
    std::copy(std::begin(code), std::end(code), data.begin());
    data[0x7FFC] = 0x00; // reset vector -> $00:8000
    data[0x7FFD] = 0x80;
    data[0x7FEE] = 0x00; // native IRQ vector -> $00:A000
    data[0x7FEF] = 0xA0;
    const u8 handler[] = {
        0xE2, 0x20,                   // SEP #$20
        0xA9, 0x01,                   // LDA #$01
        0x8D, 0x00, 0x03,             // STA $0300 (IRQ received)
        0xAD, 0x31, 0x30,             // LDA $3031 (acknowledge GSU IRQ)
        0x40,                         // RTI
    };
    std::copy(std::begin(handler), std::end(handler), data.begin() + 0x2000);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeSuperFxRom(std::move(data))));
    machine.runFrame(0);
    EXPECT_EQ(machine.bus().wram()[0x0300], static_cast<u8>(0x01));
    EXPECT_TRUE(!machine.gsu().irqPending());
    EXPECT_TRUE(!machine.gsu().running());
    EXPECT_EQ(machine.jitStats().compileFailures, 0ull);
}
