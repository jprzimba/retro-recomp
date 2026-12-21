#include "test_framework.h"
#include "core/megadrive/runtime/machine.h"
#include "common/paths.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;

namespace {

std::vector<u8> makeSaveStateRom(u8 serialByte) {
    std::vector<u8> data(0x8000, 0);
    auto put32 = [&](u32 at, u32 v) {
        data[at] = static_cast<u8>(v >> 24);
        data[at + 1] = static_cast<u8>(v >> 16);
        data[at + 2] = static_cast<u8>(v >> 8);
        data[at + 3] = static_cast<u8>(v);
    };
    put32(0x00, 0x00FFFF00);
    put32(0x04, 0x00000200);
    const char sig[] = "SEGA MEGA DRIVE ";
    std::memcpy(data.data() + 0x100, sig, 16);
    data[0x180] = 'T';
    data[0x181] = '0';
    data[0x182] = '0';
    data[0x183] = serialByte;
    data[0x1F0] = 'U';
    data[0x1B0] = 'R';
    data[0x1B1] = 'A';
    data[0x1B2] = 0xF8; // byte-odd battery SRAM
    data[0x1B3] = 0x20;
    put32(0x1B4, 0x200001);
    put32(0x1B8, 0x2003FF);

    const u8 code[] = {
        0x41, 0xF9, 0x00, 0xFF, 0x00, 0x00, // LEA $00FF0000,A0
        0x43, 0xF9, 0x00, 0x20, 0x00, 0x01, // LEA $00200001,A1
        0x13, 0xFC, 0x00, 0x01, 0x00, 0xA1, 0x12, 0x00, // MOVE.B #1,$00A11200 (release Z80 reset)
        0x33, 0xFC, 0x8F, 0x02, 0x00, 0xC0, 0x00, 0x04, // MOVE.W #$8F02,$00C00004 (auto-inc 2)
        0x33, 0xFC, 0x40, 0x00, 0x00, 0xC0, 0x00, 0x04, // MOVE.W #$4000,$00C00004 (VRAM write)
        0x33, 0xFC, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x04, // MOVE.W #$0000,$00C00004
        0x52, 0x90,                         // ADDQ.L #1,(A0)
        0x52, 0x11,                         // ADDQ.B #1,(A1)
        0x33, 0xF9, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x00, // MOVE.W $FF0000,$C00000
        0x60, 0xF0                          // BRA back to ADDQ.L
    };
    std::memcpy(data.data() + 0x200, code, sizeof(code));
    return data;
}

void runFrames(Machine &machine, int count) {
    InputState input {};
    for (int i = 0; i < count; ++i) {
        machine.runFrame(input);
    }
}

} // namespace

TEST(megadrive_save_state_roundtrip_continues_deterministically) {
    const std::vector<u8> rom = makeSaveStateRom('1');
    std::string error;

    Machine source;
    EXPECT_TRUE(source.loadRomFromMemory(rom, "savestate_test.bin", error));
    EXPECT_TRUE(source.start(error));
    runFrames(source, 30);
    const u8 sramBefore = source.bus().read8(0x200001);
    EXPECT_TRUE(sramBefore != 0);
    EXPECT_TRUE(source.bus().sramDirty());

    std::vector<u8> snapshot;
    EXPECT_TRUE(source.saveStateToMemory(snapshot, error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(snapshot.size() > 100000u);

    // A fresh machine loads the snapshot and must continue exactly like the
    // original machine (CPU, RAM, SRAM, VDP, Z80, YM2612, PSG and timing).
    Machine restored;
    EXPECT_TRUE(restored.loadRomFromMemory(rom, "savestate_test.bin", error));
    EXPECT_TRUE(restored.start(error));
    EXPECT_TRUE(restored.loadStateFromMemory(snapshot.data(), snapshot.size(), error));
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(restored.frameCount(), source.frameCount());
    EXPECT_EQ(restored.bus().read8(0x200001), static_cast<u16>(sramBefore));
    {
        std::vector<u8> roundtrip;
        EXPECT_TRUE(restored.saveStateToMemory(roundtrip, error));
        EXPECT_TRUE(roundtrip == snapshot);
    }

    runFrames(source, 40);
    runFrames(restored, 40);
    EXPECT_TRUE(source.framebuffer().pixels == restored.framebuffer().pixels);
    EXPECT_EQ(source.cpu().pc, restored.cpu().pc);
    EXPECT_EQ(source.cpu().d[0], restored.cpu().d[0]);
    EXPECT_EQ(source.bus().read8(0x200001), restored.bus().read8(0x200001));
    EXPECT_EQ(source.bus().read16(0xFF0000), restored.bus().read16(0xFF0000));

    std::vector<u8> sourceAfter;
    std::vector<u8> restoredAfter;
    EXPECT_TRUE(source.saveStateToMemory(sourceAfter, error));
    EXPECT_TRUE(restored.saveStateToMemory(restoredAfter, error));
    EXPECT_TRUE(sourceAfter == restoredAfter);
}

TEST(megadrive_save_state_real_roms_continue_identically_when_present) {
    const std::string root = findProjectRoot();
    if (root.empty()) {
        return;
    }
    for (const char *name : { "Sonic The Hedgehog 3.bin", "FIFA Soccer '95.bin" }) {
        const std::string path = joinPath(joinPath(root, "roms"), name);
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            continue;
        }
        std::string error;
        Machine original;
        EXPECT_TRUE(original.loadRom(path, error));
        EXPECT_TRUE(original.start(error));
        runFrames(original, 20);
        std::vector<u8> snapshot;
        EXPECT_TRUE(original.saveStateToMemory(snapshot, error));

        Machine restored;
        EXPECT_TRUE(restored.loadRom(path, error));
        EXPECT_TRUE(restored.start(error));
        EXPECT_TRUE(restored.loadStateFromMemory(snapshot.data(), snapshot.size(), error));
        runFrames(original, 20);
        runFrames(restored, 20);

        std::vector<u8> a;
        std::vector<u8> b;
        EXPECT_TRUE(original.saveStateToMemory(a, error));
        EXPECT_TRUE(restored.saveStateToMemory(b, error));
        EXPECT_TRUE(a == b);
        EXPECT_TRUE(original.framebuffer().pixels == restored.framebuffer().pixels);
    }
}

TEST(megadrive_save_state_file_roundtrip_and_validation) {
    const std::vector<u8> rom = makeSaveStateRom('2');
    std::string error;
    Machine source;
    EXPECT_TRUE(source.loadRomFromMemory(rom, "savestate_test.bin", error));
    EXPECT_TRUE(source.start(error));
    runFrames(source, 12);

    const auto path = std::filesystem::temp_directory_path() / "retrotests_savestate.state";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    EXPECT_TRUE(source.saveStateToFile(path.string(), error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(std::filesystem::exists(path, ec));

    Machine restored;
    EXPECT_TRUE(restored.loadRomFromMemory(rom, "savestate_test.bin", error));
    EXPECT_TRUE(restored.start(error));
    EXPECT_TRUE(restored.loadStateFromFile(path.string(), error));
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(restored.frameCount(), source.frameCount());
    EXPECT_EQ(restored.bus().read16(0xFF0000), source.bus().read16(0xFF0000));

    // Wrong-ROM states are rejected before modifying the running machine.
    const std::vector<u8> otherRom = makeSaveStateRom('3');
    Machine other;
    EXPECT_TRUE(other.loadRomFromMemory(otherRom, "other_test.bin", error));
    EXPECT_TRUE(other.start(error));
    runFrames(other, 3);
    const u64 frameBefore = other.frameCount();
    EXPECT_FALSE(other.loadStateFromFile(path.string(), error));
    EXPECT_EQ(other.frameCount(), frameBefore);

    // Corrupt payload fails the CRC check.
    {
        std::fstream f(path, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(-1, std::ios::end);
        char c = 0x5A;
        f.write(&c, 1);
    }
    EXPECT_FALSE(restored.loadStateFromFile(path.string(), error));
    std::filesystem::remove(path, ec);
}
