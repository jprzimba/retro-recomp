#include "test_framework.h"
#include "core/snes/machine.h"
#include "common/paths.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

bool loadTestRom(const char *name, SnesRom &rom) {
    const std::string root = findProjectRoot();
    if (root.empty()) {
        return false;
    }
    const std::string path = joinPath(joinPath(root, "roms"), name);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return false;
    }
    return rom.load(path);
}

void runSnesFrames(SnesMachine &machine, int count) {
    for (int i = 0; i < count; ++i) {
        machine.runFrame(0, 0);
    }
}

std::vector<u8> makeSmallSnesRom() {
    std::vector<u8> rom(0x8000, 0);
    // LoROM header at $7FC0: valid map byte, 1 -> 2 KiB SRAM, USA region.
    rom[0x7FD5] = 0x20;
    rom[0x7FD6] = 0x02;
    rom[0x7FD7] = 0x08;
    rom[0x7FD8] = 0x01;
    rom[0x7FD9] = 0x01;
    rom[0x7FDC] = 0x00;
    rom[0x7FDD] = 0x00;
    rom[0x7FDE] = 0xFF;
    rom[0x7FDF] = 0xFF;
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x70;
    return rom;
}

} // namespace

TEST(snes_sram_file_roundtrip_and_validation) {
    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(makeSmallSnesRom(), "snes_sram_test.sfc"));
    EXPECT_EQ(rom.info.sramSize, 2048u);

    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(rom));
    EXPECT_TRUE(machine.bus().sram().size() == 2048u);
    machine.bus().write(0x700000, 0x5A);
    machine.bus().write(0x700001, 0xA5);
    EXPECT_TRUE(machine.bus().sramDirty());
    EXPECT_EQ(machine.bus().read(0x700000), static_cast<u16>(0x5A));
    EXPECT_EQ(machine.bus().read(0x700001), static_cast<u16>(0xA5));

    const auto path = std::filesystem::temp_directory_path() / "snestests_sram.srm";
    const auto badPath = std::filesystem::temp_directory_path() / "snestests_sram_bad.srm";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(badPath, ec);
    EXPECT_TRUE(machine.bus().saveSramFile(path.string()));
    EXPECT_FALSE(machine.bus().sramDirty());
    EXPECT_EQ(static_cast<u32>(std::filesystem::file_size(path, ec)), 2048u);

    SnesMachine restored;
    EXPECT_TRUE(restored.loadRom(rom));
    EXPECT_TRUE(restored.bus().loadSramFile(path.string()));
    EXPECT_EQ(restored.bus().read(0x700000), static_cast<u16>(0x5A));
    EXPECT_EQ(restored.bus().read(0x700001), static_cast<u16>(0xA5));

    // Wrong-size files are rejected without overwriting live SRAM.
    {
        std::ofstream bad(badPath, std::ios::binary | std::ios::trunc);
        bad.write("short", 5);
    }
    restored.bus().write(0x700000, 0x77);
    EXPECT_FALSE(restored.bus().loadSramFile(badPath.string()));
    EXPECT_EQ(restored.bus().read(0x700000), static_cast<u16>(0x77));

    // Soft reset preserves cartridge SRAM.
    restored.reset();
    EXPECT_EQ(restored.bus().read(0x700000), static_cast<u16>(0x77));
    std::filesystem::remove(path, ec);
    std::filesystem::remove(badPath, ec);
}

TEST(snes_real_roms_sram_windows_when_present) {
    for (const char *name : { "Super Mario World (U) [!].smc", "Donkey Kong Country 3 - Dixie Kong's Double Trouble (U) [!].smc" }) {
        SnesRom rom;
        if (!loadTestRom(name, rom)) {
            continue;
        }
        EXPECT_EQ(rom.info.sramSize, 2048u);
        SnesMachine machine;
        EXPECT_TRUE(machine.loadRom(rom));
        const u32 sramAddr = (rom.info.mapMode == SnesMapMode::HiRom || rom.info.mapMode == SnesMapMode::ExHiRom) ? 0x206000u : 0x700000u;
        machine.bus().write(sramAddr, 0x6D);
        machine.bus().write(sramAddr + 1, 0xB6);
        EXPECT_TRUE(machine.bus().sramDirty());
        EXPECT_EQ(machine.bus().read(sramAddr), static_cast<u16>(0x6D));
        EXPECT_EQ(machine.bus().read(sramAddr + 1), static_cast<u16>(0xB6));

        const auto path = std::filesystem::temp_directory_path() / (std::string("snestests_") + name + ".srm");
        std::error_code ec;
        std::filesystem::remove(path, ec);
        EXPECT_TRUE(machine.bus().saveSramFile(path.string()));
        EXPECT_EQ(static_cast<u32>(std::filesystem::file_size(path, ec)), 2048u);

        SnesMachine restored;
        EXPECT_TRUE(restored.loadRom(rom));
        EXPECT_TRUE(restored.bus().loadSramFile(path.string()));
        EXPECT_EQ(restored.bus().read(sramAddr), static_cast<u16>(0x6D));
        EXPECT_EQ(restored.bus().read(sramAddr + 1), static_cast<u16>(0xB6));
        std::filesystem::remove(path, ec);
    }
}

TEST(snes_save_state_real_roms_continue_identically_when_present) {
    for (const char *name : { "Super Mario World (U) [!].smc", "Donkey Kong Country 3 - Dixie Kong's Double Trouble (U) [!].smc" }) {
        SnesRom rom;
        if (!loadTestRom(name, rom)) {
            continue;
        }
        std::string error;
        SnesMachine original;
        EXPECT_TRUE(original.loadRom(rom));
        runSnesFrames(original, 20);
        std::vector<u8> snapshot;
        EXPECT_TRUE(original.saveStateToMemory(snapshot, error));
        EXPECT_TRUE(error.empty());

        SnesMachine restored;
        EXPECT_TRUE(restored.loadRom(rom));
        EXPECT_TRUE(restored.loadStateFromMemory(snapshot.data(), snapshot.size(), error));
        EXPECT_TRUE(error.empty());
        EXPECT_EQ(restored.frameCount(), original.frameCount());

        std::vector<u8> roundtrip;
        EXPECT_TRUE(restored.saveStateToMemory(roundtrip, error));
        EXPECT_TRUE(roundtrip == snapshot);

        runSnesFrames(original, 20);
        runSnesFrames(restored, 20);
        std::vector<u8> a;
        std::vector<u8> b;
        EXPECT_TRUE(original.saveStateToMemory(a, error));
        EXPECT_TRUE(restored.saveStateToMemory(b, error));
        EXPECT_TRUE(a == b);
        EXPECT_TRUE(original.framebuffer().pixels == restored.framebuffer().pixels);
    }
}

TEST(snes_save_state_file_roundtrip_and_validation) {
    SnesRom rom;
    EXPECT_TRUE(rom.loadFromMemory(makeSmallSnesRom(), "snes_state_test.sfc"));
    std::string error;
    SnesMachine original;
    EXPECT_TRUE(original.loadRom(rom));
    original.bus().write(0x700000, 0x3C);
    runSnesFrames(original, 8);

    const auto path = std::filesystem::temp_directory_path() / "snestests_state.state";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    EXPECT_TRUE(original.saveStateToFile(path.string(), error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(std::filesystem::exists(path, ec));

    SnesMachine restored;
    EXPECT_TRUE(restored.loadRom(rom));
    EXPECT_TRUE(restored.loadStateFromFile(path.string(), error));
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(restored.frameCount(), original.frameCount());
    EXPECT_EQ(restored.bus().read(0x700000), static_cast<u16>(0x3C));

    // Different ROM rejected before mutating the running machine.
    SnesRom otherRom;
    EXPECT_TRUE(otherRom.loadFromMemory(makeSmallSnesRom(), "other_state_test.sfc"));
    otherRom.sha256 = std::string(64, 'b');
    SnesMachine other;
    EXPECT_TRUE(other.loadRom(otherRom));
    runSnesFrames(other, 2);
    const u64 frameBefore = other.frameCount();
    EXPECT_FALSE(other.loadStateFromFile(path.string(), error));
    EXPECT_EQ(other.frameCount(), frameBefore);

    // Corrupt payload fails CRC validation.
    {
        std::fstream f(path, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(-1, std::ios::end);
        char c = 0x5A;
        f.write(&c, 1);
    }
    EXPECT_FALSE(restored.loadStateFromFile(path.string(), error));
    std::filesystem::remove(path, ec);
}
