#include "test_framework.h"
#include "common/paths.h"
#include "core/snes/bus.h"
#include "core/snes/cpu/state.h"
#include "core/snes/machine.h"
#include "core/snes/recompiler/jit.h"
#include "core/snes/rom.h"
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {
SnesRom makeSdd1Rom(std::vector<u8> data) {
    SnesRom rom;
    rom.data = std::move(data);
    rom.info.mapMode = SnesMapMode::LoRom;
    rom.info.fastRom = true;
    rom.info.sdd1 = true;
    rom.info.valid = true;
    return rom;
}

u8 patternByte(u32 offset) {
    return static_cast<u8>((offset * 7u + (offset >> 16)) & 0xFFu);
}

void armDecompressionAt(SnesBus& bus, u8 bank, u16 addr, u8 size) {
    // Capture a fixed-address DMA shadow for channel 0 at bank:addr and arm
    // the S-DD1 soft/hard enable bits.
    bus.write(0x004302, static_cast<u8>(addr & 0xFF));
    bus.write(0x004303, static_cast<u8>(addr >> 8));
    bus.write(0x004304, bank);
    bus.write(0x004305, size);
    bus.write(0x004306, 0);
    bus.write(0x004800, 0x01);
    bus.write(0x004801, 0x01);
}
} // namespace

TEST(snes_sdd1_mmc_bank_registers_and_mirror_flags) {
    std::vector<u8> data(4u * 1024u * 1024u);
    for (u32 i = 0; i < data.size(); ++i) {
        data[i] = patternByte(i);
    }
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(makeSdd1Rom(std::move(data))));
    SnesBus& bus = machine.bus();
    EXPECT_TRUE(bus.sdd1Enabled());

    // System-bank LoROM window and the default MMC banks ($4804-$4807 = 0..3).
    EXPECT_EQ(bus.read(0x008000), patternByte(0x000000));
    EXPECT_EQ(bus.read(0xC00000), patternByte(0x000000));
    EXPECT_EQ(bus.read(0xC08000), patternByte(0x008000));
    EXPECT_EQ(bus.read(0xC10000), patternByte(0x010000));
    EXPECT_EQ(bus.read(0xD00000), patternByte(0x100000));
    EXPECT_EQ(bus.read(0xE00000), patternByte(0x200000));
    EXPECT_EQ(bus.read(0xF00000), patternByte(0x300000));

    // $4804 selects the 1 MiB bank exposed at $C0-$CF.
    bus.write(0x004804, 0x02);
    EXPECT_EQ(bus.sdd1().bankReg(0), static_cast<u8>(0x02));
    EXPECT_EQ(bus.read(0xC00000), patternByte(0x200000));
    bus.write(0x004805, 0x01);
    bus.write(0x004806, 0x00);
    bus.write(0x004807, 0x03);

    // $4805 bit7 mirrors $20-$3F onto $00-$1F; $4807 bit7 mirrors $A0-$BF
    // onto $80-$9F.
    EXPECT_EQ(bus.read(0x208000), patternByte(0x100000));
    bus.write(0x004805, 0x81);
    EXPECT_EQ(bus.read(0x208000), patternByte(0x000000));
    EXPECT_EQ(bus.read(0x008000), patternByte(0x000000));
    EXPECT_EQ(bus.read(0xA08000), patternByte(0x100000));
    bus.write(0x004807, 0x83);
    EXPECT_EQ(bus.read(0xA08000), patternByte(0x000000));
    EXPECT_EQ(bus.read(0x808000), patternByte(0x000000));

    // Register readback uses the S-DD1 write masks.
    EXPECT_EQ(bus.read(0x004800), static_cast<u8>(0x00));
    EXPECT_EQ(bus.read(0x004804), static_cast<u8>(0x02));
    EXPECT_EQ(bus.read(0x004805), static_cast<u8>(0x81));
}

TEST(snes_sdd1_decompression_streams_and_soft_enable_clear) {
    // Two self-contained compressed streams generated with the reference
    // S-DD1 decomposition model: mode $C0 (8bpp single plane) and mode $00
    // (2-plane interleaved, 16 bits read per two output bytes). The vectors
    // are synthetic random byte streams, not cartridge data.
    struct Vector {
        u8 header;
        std::vector<u8> compressed;
        std::vector<u8> expected;
    };
    const Vector vectors[] = {
        { 0xC0,
          { 0xC3, 0x6F, 0x31, 0x06, 0xAA, 0x74, 0x06, 0x8E, 0xA3, 0x1B, 0x06, 0x33, 0x38, 0x8C, 0x8A, 0x83 },
          { 0xEC, 0xBD, 0xF3, 0xA9, 0x3A, 0xE7, 0x78, 0x16, 0x60, 0x93, 0x51, 0x56 } },
        { 0x00,
          { 0x02, 0x3B, 0x03, 0x2E, 0x11, 0x2A, 0x32, 0xB5, 0x79, 0x08, 0x0F, 0x08, 0xB1, 0xF7, 0xED, 0x4C },
          { 0x5F, 0x04, 0x6C, 0x04, 0x47, 0x04, 0x3D, 0x40, 0x0E, 0x20, 0xC7, 0x21 } },
    };
    for (const Vector& v : vectors) {
        std::vector<u8> rom(0x10000, 0);
        rom[0] = 0x78; // reset code is irrelevant for this test
        std::copy(v.compressed.begin(), v.compressed.end(), rom.begin() + 0x1000);
        SnesBus bus;
        EXPECT_TRUE(bus.load(makeSdd1Rom(std::move(rom))));

        // Before arming the chip, $C0:1000 reads the raw compressed byte.
        EXPECT_EQ(bus.read(0xC01000), v.compressed[0]);
        armDecompressionAt(bus, 0xC0, 0x1000, static_cast<u8>(v.expected.size()));
        for (size_t i = 0; i < v.expected.size(); ++i) {
            EXPECT_EQ(bus.read(0xC01000), v.expected[i]);
        }
        // The chip clears the channel's soft-enable bit when the stream ends.
        EXPECT_EQ(bus.sdd1().r4801(), static_cast<u8>(0x00));
        EXPECT_EQ(bus.read(0xC01000), v.compressed[0]);
    }
}

TEST(snes_sdd1_decompression_zero_stream) {
    // Header $C0 (8bpp mode) followed by zero bytes encodes an all-zero
    // output stream: every Golomb run produces MPS zero bits.
    std::vector<u8> rom(0x10000, 0);
    rom[0x1000] = 0xC0;
    SnesBus bus;
    EXPECT_TRUE(bus.load(makeSdd1Rom(std::move(rom))));
    armDecompressionAt(bus, 0xC0, 0x1000, 32);
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(bus.read(0xC01000), static_cast<u8>(0x00));
    }
    EXPECT_EQ(bus.sdd1().r4801(), static_cast<u8>(0x00));
}

TEST(snes_sdd1_native_cache_skips_volatile_mmc_banks) {
    // S-DD1 remaps $20-$3F/$A0-$BF/$C0-$FF at runtime. A cached block keyed
    // only by PC from those banks can execute wrong ROM bytes (Street Fighter
    // Alpha 2 executes from $C0 after the MMC bank registers change), so the
    // persistent cache must keep stable-bank blocks only and compile volatile
    // banks on demand.
    std::vector<u8> data(0x10000, 0xEA);
    data[0] = 0xEA; // NOP
    data[1] = 0xDB; // STP ends the block
    SnesRom rom = makeSdd1Rom(std::move(data));
    rom.sha256 = std::string(64, 'a');
    rom.info.cartType = 0x43;
    SnesBus bus;
    EXPECT_TRUE(bus.load(rom));
    EXPECT_FALSE(snesSdd1StableRomAddress(0x208000));
    EXPECT_FALSE(snesSdd1StableRomAddress(0xA08000));
    EXPECT_FALSE(snesSdd1StableRomAddress(0xC00000));
    EXPECT_TRUE(snesSdd1StableRomAddress(0x008000));
    EXPECT_TRUE(snesSdd1StableRomAddress(0x408000));
    EXPECT_TRUE(snesSdd1StableRomAddress(0x808000));

    SnesCpuState state;
    SnesJit jit;
    jit.init(&bus, &state);
    EXPECT_TRUE(jit.compile(0x008000, 0) != nullptr);
    EXPECT_TRUE(jit.compile(0xC00000, 0) != nullptr);

    const std::string path = joinPath(findProjectRoot(), "build\\snes_test_sdd1_cache.snc");
    std::error_code ec;
    std::filesystem::remove(toWide(path), ec);
    std::string err;
    EXPECT_TRUE(saveSnesCache(jit, bus, rom, path, err));

    SnesJit loaded;
    SnesCpuState state2;
    loaded.init(&bus, &state2);
    const SnesCacheResult result = loadSnesCache(loaded, rom, path);
    EXPECT_TRUE(result.ok);
    EXPECT_EQ(result.entries, static_cast<u32>(1));
    EXPECT_TRUE(loaded.find(0x008000, 0) != nullptr);
    EXPECT_TRUE(loaded.find(0xC00000, 0) == nullptr);
    std::filesystem::remove(toWide(path), ec);
}
