#include "test_framework.h"
#include "core/megadrive/rom.h"
#include "core/megadrive/hardware/memory/bus.h"
#include "common/paths.h"
#include <filesystem>
#include <fstream>

using namespace RetroRecomp;

namespace {
// Synthetic ROM image (0x400 bytes of 0xAB filler) with an SRAM header
// block at $1B0: "RA", type byte, $20, start/end longs. The SEGA
// signature and reset vector are set so validateRom parses it.
Rom makeSramRom(u8 type, u32 start, u32 end) {
    Rom rom;
    rom.data.assign(0x400, 0xAB);
    const char* sig = "SEGA MEGA DRIVE ";
    for (int i = 0; sig[i] && i < 16; ++i) rom.data[0x100 + i] = static_cast<u8>(sig[i]);
    rom.data[0] = 0x00; rom.data[1] = 0xFF; rom.data[2] = 0x00; rom.data[3] = 0x00; // SP
    rom.data[4] = 0x00; rom.data[5] = 0x00; rom.data[6] = 0x02; rom.data[7] = 0x00; // entry $200
    rom.data[0x1B0] = 'R';
    rom.data[0x1B1] = 'A';
    rom.data[0x1B2] = type;
    rom.data[0x1B3] = 0x20;
    auto put32 = [&rom](u32 off, u32 v) {
        rom.data[off] = static_cast<u8>(v >> 24);
        rom.data[off + 1] = static_cast<u8>(v >> 16);
        rom.data[off + 2] = static_cast<u8>(v >> 8);
        rom.data[off + 3] = static_cast<u8>(v);
    };
    put32(0x1B4, start);
    put32(0x1B8, end);
    std::string error;
    EXPECT_TRUE(validateRom(rom.data, rom.header, error));
    return rom;
}
} // namespace

TEST(sram_header_parsed_from_rom) {
    Rom rom = makeSramRom(0xF8, 0x200001, 0x203FFF);
    EXPECT_TRUE(rom.header.sramPresent);
    EXPECT_EQ(rom.header.sramType, static_cast<u16>(0xF8));
    EXPECT_EQ(rom.header.sramStart, 0x200001u);
    EXPECT_EQ(rom.header.sramEnd, 0x203FFFu);

    Rom bare;
    bare.data.assign(0x400, 0x20);
    const char* sig = "SEGA MEGA DRIVE ";
    for (int i = 0; sig[i] && i < 16; ++i) bare.data[0x100 + i] = static_cast<u8>(sig[i]);
    bare.data[4] = 0; bare.data[5] = 0; bare.data[6] = 2; bare.data[7] = 0;
    std::string error;
    EXPECT_TRUE(validateRom(bare.data, bare.header, error));
    EXPECT_FALSE(bare.header.sramPresent);
}

TEST(sram_byte_odd_lanes_and_word_composition) {
    // $F8: battery, 8-bit odd addresses on the D0-D7 lane.
    Rom rom = makeSramRom(0xF8, 0x200001, 0x203FFF);
    Bus bus;
    bus.init(&rom);
    EXPECT_TRUE(bus.sramPresent());

    // Addresses are offset by $10 so the mirrored ROM filler byte
    // (0xAB in the test image) is intact at the even lane.
    bus.write8(0x200011, 'P');
    bus.write8(0x200013, 'S');
    EXPECT_EQ(bus.read8(0x200011), static_cast<u16>('P'));
    EXPECT_EQ(bus.read8(0x200013), static_cast<u16>('S'));
    // Even addresses stay on the ROM lane (filler 0xAB, mirrored).
    EXPECT_EQ(bus.read8(0x200012), static_cast<u16>(0xAB));
    bus.write8(0x200012, 'X'); // ignored: ROM lane
    EXPECT_EQ(bus.read8(0x200013), static_cast<u16>('S'));
    // Word at an even address: ROM high byte, SRAM low byte.
    EXPECT_EQ(bus.read16(0x200012), static_cast<u16>((0xAB << 8) | 'S'));
    EXPECT_EQ(bus.read16(0x200010), static_cast<u16>((0xAB << 8) | 'P'));
    // Word write at an even address stores only the low (odd) byte.
    bus.write16(0x200014, 0x9954);
    EXPECT_EQ(bus.read8(0x200015), static_cast<u16>(0x54));
    EXPECT_TRUE(bus.sramDirty());
}

TEST(sram_word_and_byte_even_modes) {
    {
        Rom rom = makeSramRom(0xE0, 0x200000, 0x200FFF);
        Bus bus;
        bus.init(&rom);
        bus.write16(0x200002, 0x1234);
        EXPECT_EQ(bus.read16(0x200002), static_cast<u16>(0x1234));
        EXPECT_EQ(bus.read8(0x200002), static_cast<u16>(0x12));
        EXPECT_EQ(bus.read8(0x200003), static_cast<u16>(0x34));
    }
    {
        // $F0: byte-even mirrors the lanes of byte-odd.
        Rom rom = makeSramRom(0xF0, 0x200000, 0x203FFE);
        Bus bus;
        bus.init(&rom);
        bus.write8(0x200010, 'A');
        EXPECT_EQ(bus.read8(0x200010), static_cast<u16>('A'));
        EXPECT_EQ(bus.read8(0x200011), static_cast<u16>(0xAB)); // ROM low lane
        EXPECT_EQ(bus.read16(0x200010), static_cast<u16>(('A' << 8) | 0xAB));
    }
}

TEST(sram_absent_rom_ignores_writes) {
    Rom rom;
    rom.data.assign(0x400, 0xAB);
    const char* sig = "SEGA MEGA DRIVE ";
    for (int i = 0; sig[i] && i < 16; ++i) rom.data[0x100 + i] = static_cast<u8>(sig[i]);
    rom.data[4] = 0; rom.data[5] = 0; rom.data[6] = 2; rom.data[7] = 0;
    std::string error;
    EXPECT_TRUE(validateRom(rom.data, rom.header, error));
    Bus bus;
    bus.init(&rom);
    EXPECT_FALSE(bus.sramPresent());
    bus.write8(0x200001, 'P');
    EXPECT_EQ(bus.read8(0x200001), static_cast<u16>(0xAB)); // mirrored ROM filler
    EXPECT_FALSE(bus.sramDirty());
}

TEST(sram_file_persistence_roundtrip) {
    const auto path = std::filesystem::temp_directory_path() / "retrotests_sram.srm";
    const auto badPath = std::filesystem::temp_directory_path() / "retrotests_sram_bad.srm";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(badPath, ec);

    Rom rom = makeSramRom(0xF8, 0x200001, 0x203FFF);
    Bus bus;
    bus.init(&rom);
    bus.write8(0x200001, 'P');
    bus.write8(0x200003, 'S');
    EXPECT_TRUE(bus.sramDirty());
    EXPECT_TRUE(bus.saveSramFile(path.string()));
    EXPECT_FALSE(bus.sramDirty());
    EXPECT_EQ(static_cast<u32>(std::filesystem::file_size(path, ec)), 0x2000u);

    Bus fresh;
    fresh.init(&rom);
    EXPECT_EQ(fresh.read8(0x200001), static_cast<u16>(0));
    EXPECT_TRUE(fresh.loadSramFile(path.string()));
    EXPECT_EQ(fresh.read8(0x200001), static_cast<u16>('P'));
    EXPECT_EQ(fresh.read8(0x200003), static_cast<u16>('S'));

    // A wrong-size .srm must be rejected without overwriting live SRAM.
    {
        std::ofstream bad(badPath, std::ios::binary | std::ios::trunc);
        bad.write("short", 5);
    }
    fresh.write8(0x200001, 'Q');
    EXPECT_FALSE(fresh.loadSramFile(badPath.string()));
    EXPECT_EQ(fresh.read8(0x200001), static_cast<u16>('Q'));

    std::filesystem::remove(path, ec);
    std::filesystem::remove(badPath, ec);
}

TEST(sram_real_sonic3_fram_and_fifa95_windows) {
    // Optional real-ROM coverage when the user's test dumps are present.
    // Sonic 3's FRAM and FIFA '95's battery SRAM both declare RA/$F8 but
    // different window sizes (512 bytes vs 8192 bytes).
    const std::string root = findProjectRoot();
    if (root.empty()) {
        return;
    }
    struct Case {
        const char *name;
        u32 lastOddAddress;
        u32 expectedFileSize;
    };
    const Case cases[] = {
        { "Sonic The Hedgehog 3.bin", 0x2003FF, 512 },
        { "FIFA Soccer '95.bin", 0x203FFF, 8192 },
    };
    for (const auto &c : cases) {
        const std::string path = joinPath(joinPath(root, "roms"), c.name);
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            continue;
        }
        Rom rom;
        EXPECT_TRUE(rom.load(path));
        EXPECT_TRUE(rom.header.sramPresent);
        EXPECT_EQ(rom.header.sramType, static_cast<u16>(0xF8));
        Bus bus;
        bus.init(&rom);
        EXPECT_TRUE(bus.sramPresent());
        bus.write8(c.lastOddAddress, 0x5A);
        EXPECT_EQ(bus.read8(c.lastOddAddress), static_cast<u16>(0x5A));
        const auto savePath = std::filesystem::temp_directory_path() / (std::string("retrotests_") + c.name + ".srm");
        EXPECT_TRUE(bus.saveSramFile(savePath.string()));
        EXPECT_EQ(static_cast<u32>(std::filesystem::file_size(savePath, ec)), c.expectedFileSize);
        Bus loaded;
        loaded.init(&rom);
        EXPECT_TRUE(loaded.loadSramFile(savePath.string()));
        EXPECT_EQ(loaded.read8(c.lastOddAddress), static_cast<u16>(0x5A));
        std::filesystem::remove(savePath, ec);
    }
}

TEST(eeprom_serial_protocol) {
    // 16 Ton bit-bangs a 93C46-class EEPROM through the single port
    // byte at $200001 (header type $E8): bit1 = SK, bit0 = DI on
    // writes; DO on bit1 and ready on bit0 on reads. Framing per the
    // guest routines: preamble 03/02/00, command = addr[5:0] then
    // opcode (01 read / 00 write) MSB-first, a ready test, then
    // serial data with an unsampled inter-byte toggle pulse.
    Rom rom = makeSramRom(0xE8, 0x200001, 0x200001);
    Bus bus;
    bus.init(&rom);
    EXPECT_TRUE(bus.eepromPresent());
    EXPECT_FALSE(bus.sramDirty());
    constexpr u32 kPort = 0x200001;
    auto preamble = [&] {
        bus.write8(kPort, 0x03);
        bus.write8(kPort, 0x02);
        bus.write8(kPort, 0x00);
    };
    auto pulseBit = [&](bool di) {
        bus.write8(kPort, static_cast<u8>(di ? 0x01 : 0x00));
        bus.write8(kPort, static_cast<u8>(di ? 0x03 : 0x02));
    };
    auto sendCommand = [&](u32 addr, bool isRead) {
        preamble();
        const u32 cmd = (addr << 2) | (isRead ? 1u : 0u);
        for (int i = 7; i >= 0; --i) pulseBit(((cmd >> i) & 1) != 0);
    };
    auto readyTest = [&] {
        bus.write8(kPort, 0x01);
        bus.write8(kPort, 0x03);
        EXPECT_EQ(bus.read8(kPort) & 0x01, 0u); // ready: bit0 low
    };
    auto readWord = [&](u32 addr) {
        sendCommand(addr, true);
        readyTest();
        bus.write8(kPort, 0x01); // SK low: enter data-out
        u32 value = 0;
        for (int bit = 0; bit < 16; ++bit) {
            if (bit == 8) { // inter-byte toggle pulse (not sampled)
                bus.write8(kPort, 0x00);
                bus.write8(kPort, 0x02);
                bus.write8(kPort, 0x00);
            }
            bus.write8(kPort, 0x03);
            value = (value << 1) | static_cast<u32>((bus.read8(kPort) >> 1) & 1);
            bus.write8(kPort, 0x01);
        }
        bus.write8(kPort, 0x03); // termination tail
        bus.write8(kPort, 0x01);
        bus.write8(kPort, 0x00);
        bus.write8(kPort, 0x02);
        bus.write8(kPort, 0x03);
        return static_cast<u16>(value);
    };

    EXPECT_EQ(readWord(0), static_cast<u16>(0xFFFF)); // erased state

    // Write the even/odd pair (0x1234 at word 0, 0xABCD at word 1) the
    // way the guest does: 32 bits MSB-first after the ready test.
    sendCommand(0, false);
    readyTest();
    bus.write8(kPort, 0x01);
    const u32 pair = (0x1234u << 16) | 0xABCDu;
    for (int i = 31; i >= 0; --i) pulseBit(((pair >> i) & 1) != 0);
    EXPECT_TRUE(bus.sramDirty());
    EXPECT_EQ(readWord(0), static_cast<u16>(0x1234));
    EXPECT_EQ(readWord(1), static_cast<u16>(0xABCD));
    EXPECT_EQ(readWord(2), static_cast<u16>(0xFFFF));
}
