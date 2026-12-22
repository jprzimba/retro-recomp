#include "test_framework.h"
#include "common/paths.h"
#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/io/joypad.h"
#include "core/psx/hardware/io/memory_card.h"
#include "core/psx/machine.h"
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {

u8 cardReadByte(io::MemoryCard &card, u8 send) {
    return card.transfer(send).data;
}

u8 cardWriteSector(io::MemoryCard &card, u32 sector, const std::vector<u8> &data) {
    card.resetTransfer();
    EXPECT_EQ(cardReadByte(card, 0x81), 0xFFu);
    (void)cardReadByte(card, 0x57); // command -> FLAG
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Au);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Du);
    const u8 msb = static_cast<u8>((sector >> 8) & 0xFFu);
    const u8 lsb = static_cast<u8>(sector & 0xFFu);
    EXPECT_EQ(cardReadByte(card, msb), 0x00u);
    EXPECT_EQ(cardReadByte(card, lsb), msb);
    u8 prev = lsb;
    for (u8 value : data) {
        EXPECT_EQ(cardReadByte(card, value), prev);
        prev = value;
    }
    u8 checksum = static_cast<u8>(msb ^ lsb);
    for (u8 value : data) {
        checksum = static_cast<u8>(checksum ^ value);
    }
    EXPECT_EQ(cardReadByte(card, checksum), prev);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Cu);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Du);
    return cardReadByte(card, 0x00);
}

struct CardReadResult {
    u8 flag = 0;
    std::vector<u8> data;
    u8 checksum = 0;
    u8 end = 0;
};

CardReadResult cardReadSector(io::MemoryCard &card, u32 sector) {
    CardReadResult out;
    card.resetTransfer();
    EXPECT_EQ(cardReadByte(card, 0x81), 0xFFu);
    out.flag = cardReadByte(card, 0x52);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Au);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Du);
    const u8 msb = static_cast<u8>((sector >> 8) & 0xFFu);
    const u8 lsb = static_cast<u8>(sector & 0xFFu);
    EXPECT_EQ(cardReadByte(card, msb), 0x00u);
    EXPECT_EQ(cardReadByte(card, lsb), msb);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Cu);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Du);
    EXPECT_EQ(cardReadByte(card, 0x80), msb);
    EXPECT_EQ(cardReadByte(card, 0x00), lsb);
    out.data.reserve(io::MemoryCard::kSectorSize);
    for (u32 i = 0; i < io::MemoryCard::kSectorSize; ++i) {
        out.data.push_back(cardReadByte(card, 0x00));
    }
    out.checksum = cardReadByte(card, 0x00);
    out.end = cardReadByte(card, 0x00);
    return out;
}

void selectJoypadCard(io::Joypad &joypad, int slot) {
    joypad.write8(0xA, 0x00); // deselect/reset protocol
    joypad.write8(0xA, 0x02); // keep device selected across transfers
    joypad.write8(0xB, slot == 0 ? 0x00 : 0x20); // JOY_CTRL bit 13 = port/slot
}

u8 joypadTransfer(io::Joypad &joypad, u8 value) {
    joypad.write8(0, value);
    return joypad.read8(0);
}

void writeCardViaJoypad(io::Joypad &joypad, int slot, u32 sector, const std::vector<u8> &data) {
    selectJoypadCard(joypad, slot);
    EXPECT_EQ(joypadTransfer(joypad, 0x81), 0xFFu);
    (void)joypadTransfer(joypad, 0x57);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Au);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Du);
    const u8 msb = static_cast<u8>((sector >> 8) & 0xFFu);
    const u8 lsb = static_cast<u8>(sector & 0xFFu);
    EXPECT_EQ(joypadTransfer(joypad, msb), 0x00u);
    EXPECT_EQ(joypadTransfer(joypad, lsb), msb);
    u8 checksum = static_cast<u8>(msb ^ lsb);
    for (u8 value : data) {
        (void)joypadTransfer(joypad, value);
        checksum = static_cast<u8>(checksum ^ value);
    }
    (void)joypadTransfer(joypad, checksum);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Cu);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Du);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x47u);
}

void runFrames(PsxMachine &machine, int frames) {
    for (int i = 0; i < frames; ++i) {
        machine.runFrame();
    }
}

void setupMachine(PsxMachine &machine) {
    machine.reset();
    // Small deterministic MIPS loop: increment $t0 and store it at RAM 0x100.
    machine.ram().write<u32>(0x10000u, 0x24080000u); // addiu $t0,$zero,0
    machine.ram().write<u32>(0x10004u, 0x25080001u); // addiu $t0,$t0,1
    machine.ram().write<u32>(0x10008u, 0xAC080100u); // sw $t0,0x100($zero)
    machine.ram().write<u32>(0x1000Cu, 0x08004000u); // j 0x80010000
    machine.ram().write<u32>(0x10010u, 0x00000000u); // nop
    machine.cpu().reset(0x80010000u);
    machine.ram().write<u32>(0x200u, 0x12345678u);
    machine.cpu().bus().write32(0x1F800010u, 0xA1B2C3D4u); // scratchpad
    machine.gpu().set_vram_pos<true>(7, 9, 0x2B5Cu);
    machine.gpu().set_vram_pos<true>(1023, 511, 0x7FFFu);
    machine.spu().writeReg(0x1A6, 0x0010); // transfer address
    machine.spu().writeReg(0x1A8, 0x3456u);
    machine.spu().writeReg(0x1A8, 0x789Au);
    machine.cpu().bus().write16(0x1F801108u, 0x1234u); // timer0 target
    machine.cpu().bus().write16(0x1F801100u, 0x0040u); // timer0 counter
    machine.cpu().bus().write32(0x1F8010F4u, 0x7F800000u); // DICR master enable
    machine.cdrom().write_reg(0, 0);
    machine.cdrom().write_reg(1, 0x01); // Getstat command pending

    std::vector<u8> pattern(io::MemoryCard::kSectorSize);
    for (u32 i = 0; i < pattern.size(); ++i) {
        pattern[i] = static_cast<u8>((i * 13u + 7u) & 0xFFu);
    }
    EXPECT_EQ(cardWriteSector(machine.memoryCard(0), 0x40u, pattern), 0x47u);
    for (u8 &value : pattern) {
        value = static_cast<u8>(value ^ 0x5Au);
    }
    EXPECT_EQ(cardWriteSector(machine.memoryCard(1), 0x41u, pattern), 0x47u);
    machine.setButton(io::BTN_CROSS, true);
}

} // namespace

TEST(psx_memory_card_formatted_layout_and_protocol) {
    io::MemoryCard card;
    EXPECT_EQ(card.imageSize(), 128u * 1024u);
    EXPECT_EQ(card.image()[0], static_cast<u8>('M'));
    EXPECT_EQ(card.image()[1], static_cast<u8>('C'));
    EXPECT_EQ(card.image()[0x7F], 0x0Eu);
    for (u32 frame = 1; frame <= 15; ++frame) {
        const size_t off = static_cast<size_t>(frame) * io::MemoryCard::kSectorSize;
        EXPECT_EQ(card.image()[off], 0xA0u);
        EXPECT_EQ(card.image()[off + 0x7F], 0xA0u);
    }
    EXPECT_FALSE(card.dirty());

    // Get ID command ('S'): 5A 5D 5C 5D 04 00 00 80 after FLAG.
    card.resetTransfer();
    EXPECT_EQ(cardReadByte(card, 0x81), 0xFFu);
    EXPECT_EQ(cardReadByte(card, 0x53), 0x08u);
    const u8 expectedId[8] = { 0x5A, 0x5D, 0x5C, 0x5D, 0x04, 0x00, 0x00, 0x80 };
    for (u8 expected : expectedId) {
        EXPECT_EQ(cardReadByte(card, 0x00), expected);
    }

    std::vector<u8> pattern(io::MemoryCard::kSectorSize);
    for (u32 i = 0; i < pattern.size(); ++i) {
        pattern[i] = static_cast<u8>(i * 3u + 1u);
    }
    // Keep the sector's XOR non-zero so a wrong-sector checksum is caught.
    pattern[0] = static_cast<u8>(pattern[0] ^ 0x5Au);
    EXPECT_EQ(cardWriteSector(card, 0x40u, pattern), 0x47u);
    EXPECT_TRUE(card.dirty());
    const CardReadResult read = cardReadSector(card, 0x40u);
    EXPECT_EQ(read.end, 0x47u);
    EXPECT_EQ(read.flag, 0x00u); // write cleared the directory-unread bit
    EXPECT_TRUE(read.data == pattern);
    u8 expectedChecksum = static_cast<u8>(0x00 ^ 0x40);
    for (u8 value : pattern) {
        expectedChecksum = static_cast<u8>(expectedChecksum ^ value);
    }
    EXPECT_EQ(read.checksum, expectedChecksum);

    // Invalid checksum reports 4Eh and leaves the stored sector intact.
    card.resetTransfer();
    (void)cardReadByte(card, 0x81);
    (void)cardReadByte(card, 0x57);
    (void)cardReadByte(card, 0x00);
    (void)cardReadByte(card, 0x00);
    (void)cardReadByte(card, 0x00);
    (void)cardReadByte(card, 0x40);
    for (u8 value : pattern) {
        (void)cardReadByte(card, value);
    }
    (void)cardReadByte(card, 0x00); // wrong checksum
    (void)cardReadByte(card, 0x00); // 5C
    (void)cardReadByte(card, 0x00); // 5D
    EXPECT_EQ(cardReadByte(card, 0x00), 0x4Eu);
    const CardReadResult afterBadWrite = cardReadSector(card, 0x40u);
    EXPECT_TRUE(afterBadWrite.data == pattern);

    // Out-of-range sector read aborts with FFFF confirmed address.
    card.resetTransfer();
    (void)cardReadByte(card, 0x81);
    (void)cardReadByte(card, 0x52);
    (void)cardReadByte(card, 0x00);
    (void)cardReadByte(card, 0x00);
    (void)cardReadByte(card, 0x04);
    (void)cardReadByte(card, 0x00);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Cu);
    EXPECT_EQ(cardReadByte(card, 0x00), 0x5Du);
    EXPECT_EQ(cardReadByte(card, 0x00), 0xFFu);
    EXPECT_EQ(cardReadByte(card, 0x00), 0xFFu);

    // Invalid command returns FLAG and aborts.
    card.resetTransfer();
    EXPECT_EQ(cardReadByte(card, 0x81), 0xFFu);
    EXPECT_EQ(cardReadByte(card, 0x99), afterBadWrite.flag);
    EXPECT_EQ(cardReadByte(card, 0x00), 0xFFu);
}

TEST(psx_joypad_selects_memory_card_slot_1_and_slot_2) {
    io::Joypad joypad;
    joypad.reset();

    std::vector<u8> slot1Data(io::MemoryCard::kSectorSize, 0x11);
    std::vector<u8> slot2Data(io::MemoryCard::kSectorSize, 0x22);
    writeCardViaJoypad(joypad, 0, 0x40u, slot1Data);
    writeCardViaJoypad(joypad, 1, 0x40u, slot2Data);

    const size_t off = 0x40u * io::MemoryCard::kSectorSize;
    EXPECT_EQ(joypad.memoryCard(0).image()[off], 0x11u);
    EXPECT_EQ(joypad.memoryCard(0).image()[off + 127], 0x11u);
    EXPECT_EQ(joypad.memoryCard(1).image()[off], 0x22u);
    EXPECT_EQ(joypad.memoryCard(1).image()[off + 127], 0x22u);
    EXPECT_TRUE(joypad.memoryCard(0).dirty());
    EXPECT_TRUE(joypad.memoryCard(1).dirty());

    // Reading slot 1 through the joypad returns its own sector, not slot 2.
    selectJoypadCard(joypad, 0);
    EXPECT_EQ(joypadTransfer(joypad, 0x81), 0xFFu);
    (void)joypadTransfer(joypad, 0x52); // FLAG
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Au);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Du);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x00u);
    EXPECT_EQ(joypadTransfer(joypad, 0x40), 0x00u);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Cu);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x5Du);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x00u);
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x40u);
    for (u32 i = 0; i < io::MemoryCard::kSectorSize; ++i) {
        EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x11u);
    }
    (void)joypadTransfer(joypad, 0x00); // checksum
    EXPECT_EQ(joypadTransfer(joypad, 0x00), 0x47u);
}

TEST(psx_memory_card_file_roundtrip_and_validation) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_psx_memory_card_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto cardPath = dir / io::MemoryCard::kCard1FileName;
    const auto badPath = dir / "bad_card.mcd";

    io::MemoryCard card;
    std::vector<u8> pattern(io::MemoryCard::kSectorSize);
    for (u32 i = 0; i < pattern.size(); ++i) {
        pattern[i] = static_cast<u8>((i * 29u + 3u) & 0xFFu);
    }
    EXPECT_EQ(cardWriteSector(card, 0x80u, pattern), 0x47u);
    EXPECT_TRUE(card.dirty());

    std::string error;
    EXPECT_TRUE(card.saveFile(cardPath.string(), error));
    EXPECT_EQ(static_cast<u32>(std::filesystem::file_size(cardPath, ec)), io::MemoryCard::kSize);

    io::MemoryCard restored;
    EXPECT_TRUE(restored.loadFile(cardPath.string(), error));
    EXPECT_FALSE(restored.dirty());
    EXPECT_TRUE(std::memcmp(restored.image(), card.image(), io::MemoryCard::kSize) == 0);

    // Wrong-size files are rejected without overwriting the live card.
    {
        std::ofstream bad(badPath, std::ios::binary | std::ios::trunc);
        bad.write("short", 5);
    }
    EXPECT_FALSE(restored.loadFile(badPath.string(), error));
    EXPECT_TRUE(std::memcmp(restored.image(), card.image(), io::MemoryCard::kSize) == 0);
    std::filesystem::remove_all(dir, ec);
}

TEST(psx_save_state_memory_roundtrip_and_continuation) {
    PsxMachine original;
    setupMachine(original);
    runFrames(original, 8);

    std::string error;
    std::vector<u8> snapshot;
    EXPECT_TRUE(original.saveStateToMemory(snapshot, error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(snapshot.size() > 4u * 1024u * 1024u);

    PsxMachine restored;
    restored.setUseJit(original.usingJit());
    EXPECT_TRUE(restored.loadStateFromMemory(snapshot.data(), snapshot.size(), error));
    EXPECT_TRUE(error.empty());

    // The complete serialized payload round-trips byte-for-byte.
    std::vector<u8> roundtrip;
    EXPECT_TRUE(restored.saveStateToMemory(roundtrip, error));
    EXPECT_TRUE(roundtrip == snapshot);

    // Memory card contents and protocol state are part of the snapshot.
    const size_t cardOff = 0x40u * io::MemoryCard::kSectorSize;
    EXPECT_EQ(restored.memoryCard(0).image()[cardOff], original.memoryCard(0).image()[cardOff]);
    EXPECT_TRUE(restored.memoryCard(0).dirty());
    EXPECT_EQ(restored.cpu().pc(), original.cpu().pc());
    EXPECT_EQ(restored.cpu().registerValue(8), original.cpu().registerValue(8));
    EXPECT_EQ(restored.spu().ram()[0x80], original.spu().ram()[0x80]);
    EXPECT_EQ(restored.gpu().get_vram_pos(7, 9), 0x2B5Cu);
    EXPECT_EQ(restored.cpu().bus().read32(0x1F800010u), 0xA1B2C3D4u);
    EXPECT_EQ(restored.ram().read<u32>(0x200u), 0x12345678u);

    runFrames(original, 12);
    runFrames(restored, 12);
    std::vector<u8> a;
    std::vector<u8> b;
    EXPECT_TRUE(original.saveStateToMemory(a, error));
    EXPECT_TRUE(restored.saveStateToMemory(b, error));
    EXPECT_TRUE(a == b);
    std::vector<u32> rgbaA;
    std::vector<u32> rgbaB;
    int wA = 0, hA = 0, wB = 0, hB = 0;
    original.renderFrame(rgbaA, wA, hA);
    restored.renderFrame(rgbaB, wB, hB);
    EXPECT_EQ(wA, wB);
    EXPECT_EQ(hA, hB);
    EXPECT_TRUE(rgbaA == rgbaB);
    EXPECT_EQ(original.ram().read<u32>(0x100u), restored.ram().read<u32>(0x100u));
}

TEST(psx_save_state_file_validation_and_disc_identity) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_psx_save_state_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto statePath = dir / "saves" / "game_slot1.state";

    const std::string discA(64, 'a');
    const std::string discB(64, 'b');

    PsxMachine source;
    source.setDiscSha256(discA);
    setupMachine(source);
    runFrames(source, 4);
    std::string error;
    EXPECT_TRUE(source.saveStateToFile(statePath.string(), error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(std::filesystem::exists(statePath, ec));

    PsxMachine restored;
    restored.setDiscSha256(discA);
    EXPECT_TRUE(restored.loadStateFromFile(statePath.string(), error));
    std::vector<u8> sourceState;
    std::vector<u8> restoredState;
    EXPECT_TRUE(source.saveStateToMemory(sourceState, error));
    EXPECT_TRUE(restored.saveStateToMemory(restoredState, error));
    EXPECT_TRUE(sourceState == restoredState);

    // A different disc identity is rejected before mutating the machine.
    PsxMachine other;
    other.setDiscSha256(discB);
    setupMachine(other);
    runFrames(other, 2);
    std::vector<u8> before;
    EXPECT_TRUE(other.saveStateToMemory(before, error));
    EXPECT_FALSE(other.loadStateFromFile(statePath.string(), error));
    EXPECT_TRUE(error.find("different PlayStation disc") != std::string::npos);
    std::vector<u8> after;
    EXPECT_TRUE(other.saveStateToMemory(after, error));
    EXPECT_TRUE(after == before);

    // Corrupt payload fails CRC and leaves the running machine untouched.
    {
        std::fstream f(statePath, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(-1, std::ios::end);
        char c = 0x5A;
        f.write(&c, 1);
    }
    EXPECT_FALSE(restored.loadStateFromFile(statePath.string(), error));
    EXPECT_TRUE(error.find("checksum") != std::string::npos);
    std::vector<u8> stillRestored;
    EXPECT_TRUE(restored.saveStateToMemory(stillRestored, error));
    EXPECT_TRUE(stillRestored == sourceState);

    // Truncated state files are rejected.
    {
        std::ofstream shortFile(dir / "short.state", std::ios::binary | std::ios::trunc);
        shortFile.write("RRPSST01", 8);
    }
    EXPECT_FALSE(restored.loadStateFromFile((dir / "short.state").string(), error));
    std::filesystem::remove_all(dir, ec);
}
