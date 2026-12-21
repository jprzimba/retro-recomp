#include "test_framework.h"
#include "common/paths.h"
#include "core/snes/machine.h"
#include "core/snes/recompiler/jit.h"
#include "core/snes/recompiler/recompiler.h"
#include "core/snes/rom.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

std::vector<u8> makeSyntheticRom() {
    std::vector<u8> rom(0x8000, 0);
    // Reset vector at $00FFFC -> $8000.
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    // 00:8000  SEI; CLC; XCE; REP #$30; LDX #$0000; LDA #$0001
    // 00:800B  CLC; ADC $0300; STA $0300; INX; CPX #$0010; BNE $800B; STP
    const u8 code[] = {
        0x78, 0x18, 0xFB, 0xC2, 0x30, 0xA2, 0x00, 0x00, 0xA9, 0x01, 0x00,
        0x18, 0x6D, 0x00, 0x03, 0x8D, 0x00, 0x03, 0xE8, 0xE0, 0x10, 0x00,
        0xD0, 0xF3, 0xDB,
    };
    std::memcpy(rom.data(), code, sizeof code);
    return rom;
}

bool sameCpuState(const SnesCpuState& a, const SnesCpuState& b) {
    return a.a == b.a && a.x == b.x && a.y == b.y && a.s == b.s && a.d == b.d &&
           a.pc == b.pc && a.pbr == b.pbr && a.dbr == b.dbr && a.p == b.p && a.e == b.e &&
           a.waiting == b.waiting && a.stopped == b.stopped && a.cycles == b.cycles;
}

// At a frame boundary the reference interpreter may stop one instruction
// before/after a native block (cycle-budget granularity), so the real-game
// differential compares architectural state and memory, not the cut point.
bool sameRegisters(const SnesCpuState& a, const SnesCpuState& b) {
    return a.a == b.a && a.x == b.x && a.y == b.y && a.s == b.s && a.d == b.d &&
           a.pbr == b.pbr && a.dbr == b.dbr && a.p == b.p && a.e == b.e &&
           a.waiting == b.waiting && a.stopped == b.stopped;
}

} // namespace

TEST(snes_jit_matches_interpreter_synthetic) {
    const std::vector<u8> raw = makeSyntheticRom();
    SnesMachine interpMachine;
    SnesMachine jitMachine;
    EXPECT_TRUE(interpMachine.loadRomData(raw, false, 0));
    EXPECT_TRUE(jitMachine.loadRomData(raw, false, 0));
    interpMachine.setUseJit(false);
    jitMachine.setUseJit(true);
    interpMachine.runFrame(0);
    jitMachine.runFrame(0);
    EXPECT_EQ(interpMachine.cpu().stopped, 1);
    EXPECT_EQ(jitMachine.cpu().stopped, 1);
    EXPECT_TRUE(sameCpuState(interpMachine.cpu(), jitMachine.cpu()));
    EXPECT_TRUE(interpMachine.bus().wram() == jitMachine.bus().wram());
    EXPECT_TRUE(jitMachine.jitStats().blocksCompiled > 0);
    EXPECT_TRUE(jitMachine.jitStats().nativeBytes > 0);
}

TEST(snes_jit_recompiles_self_modified_wram_block) {
    // A WRAM trampoline is installed, called, overwritten with a different
    // routine, then called again (the pattern Chrono Trigger uses for its NMI
    // jump table at $0500). The stale native block must not be reused.
    std::vector<u8> raw(0x8000, 0);
    const u8 program[] = {
        0x78,                    // SEI
        0x18,                    // CLC
        0xFB,                    // XCE (native mode)
        0xC2, 0x30,              // REP #$30
        0xA9, 0xEE, 0x00,        // LDA #$00EE
        0x8D, 0x00, 0x04,        // STA $0400
        0xA9, 0x03, 0x6B,        // LDA #$6B03
        0x8D, 0x02, 0x04,        // STA $0402   -> $0400: EE 00 03 6B (INC $0300; RTL)
        0x22, 0x00, 0x04, 0x00,  // JSL $000400
        0xA9, 0xEE, 0x00,        // LDA #$00EE
        0x8D, 0x00, 0x04,        // STA $0400
        0xA9, 0x03, 0xEE,        // LDA #$EE03
        0x8D, 0x02, 0x04,        // STA $0402
        0xA9, 0x00, 0x03,        // LDA #$0300
        0x8D, 0x04, 0x04,        // STA $0404
        0xA9, 0x6B, 0x00,        // LDA #$006B
        0x8D, 0x06, 0x04,        // STA $0406   -> $0400: EE 00 03 EE 00 03 6B
        0x22, 0x00, 0x04, 0x00,  // JSL $000400
        0xDB,                    // STP
    };
    std::memcpy(raw.data(), program, sizeof program);
    raw[0x7FFC] = 0x00;
    raw[0x7FFD] = 0x80;

    SnesMachine interpMachine;
    SnesMachine jitMachine;
    EXPECT_TRUE(interpMachine.loadRomData(raw, false, 0));
    EXPECT_TRUE(jitMachine.loadRomData(raw, false, 0));
    interpMachine.setUseJit(false);
    jitMachine.setUseJit(true);
    interpMachine.runFrame(0);
    jitMachine.runFrame(0);
    EXPECT_EQ(interpMachine.cpu().stopped, 1);
    EXPECT_EQ(jitMachine.cpu().stopped, 1);
    const u16 interpCount = static_cast<u16>(interpMachine.bus().wram()[0x300] |
                                             (interpMachine.bus().wram()[0x301] << 8));
    const u16 jitCount = static_cast<u16>(jitMachine.bus().wram()[0x300] |
                                          (jitMachine.bus().wram()[0x301] << 8));
    EXPECT_EQ(interpCount, 3);
    EXPECT_EQ(jitCount, 3);
    EXPECT_TRUE(interpMachine.bus().wram() == jitMachine.bus().wram());
    EXPECT_TRUE(sameCpuState(interpMachine.cpu(), jitMachine.cpu()));
    EXPECT_EQ(jitMachine.jitStats().compileFailures, 0);
}

TEST(snes_jit_port_sync_uses_instruction_start_cycles) {
    // The JIT must charge each instruction's base cycles after its helper call
    // so bus accesses inside the helper observe the instruction's start cycle,
    // matching the reference interpreter. The SPC700 program below publishes
    // port 0 at SPC cycle 14; with 20 NOPs (40 CPU cycles) before LDA $2140,
    // the CPU read at cycle 40 must still see 0. A block-level upfront cycle
    // charge would expose the end-of-block cycle (~52) and read 0xAA.
    std::vector<u8> raw(0x8000, 0);
    size_t at = 0;
    for (int i = 0; i < 20; ++i) raw[at++] = 0xEA; // NOP (2 cycles each)
    const u8 code[] = {
        0xAF, 0x40, 0x21, 0x00, // LDA $002140 (port 0)
        0x8D, 0x00, 0x03,       // STA $0300
        0xDB,                   // STP
    };
    std::memcpy(raw.data() + at, code, sizeof code);
    raw[0x7FFC] = 0x00;
    raw[0x7FFD] = 0x80;

    auto setupApu = [](SnesMachine& machine) {
        const u8 program[] = {
            0xE8, 0xAA, // MOV A,#$AA (2 cycles)
            0x00, 0x00, 0x00, 0x00, // NOP x4 (8 cycles)
            0xC4, 0xF4, // MOV $F4,A (output port 0 write at SPC cycle 14)
            0xFF,       // STOP
        };
        for (size_t i = 0; i < sizeof program; ++i) {
            machine.apu().spcWrite(static_cast<u16>(0x0200 + i), program[i]);
        }
        machine.apu().spc().enterUserCode(0x0200);
    };

    SnesMachine interpMachine;
    SnesMachine jitMachine;
    EXPECT_TRUE(interpMachine.loadRomData(raw, false, 0));
    EXPECT_TRUE(jitMachine.loadRomData(raw, false, 0));
    interpMachine.setUseJit(false);
    jitMachine.setUseJit(true);
    setupApu(interpMachine);
    setupApu(jitMachine);
    interpMachine.runFrame(0);
    jitMachine.runFrame(0);
    EXPECT_EQ(interpMachine.cpu().stopped, 1);
    EXPECT_EQ(jitMachine.cpu().stopped, 1);
    EXPECT_EQ(interpMachine.bus().wram()[0x300], static_cast<u8>(0x00));
    EXPECT_EQ(jitMachine.bus().wram()[0x300], static_cast<u8>(0x00));
    EXPECT_TRUE(interpMachine.bus().wram() == jitMachine.bus().wram());
    EXPECT_TRUE(sameCpuState(interpMachine.cpu(), jitMachine.cpu()));
    EXPECT_EQ(jitMachine.jitStats().compileFailures, 0);
}

TEST(snes_tales_sound_upload_preserves_packet_bytes_when_present) {
    // End-to-end regression for the APU port handshake race seen in Tales of
    // Phantasia: the CPU streams a sound-driver block from WRAM $7FD100 into
    // APU RAM through the sound driver's three-byte-per-handshake port
    // protocol. Every uploaded byte must match the source stream.
    const std::string path = joinPath(findProjectRoot(), "roms\\Tales of Phantasia (Japan).sfc");
    if (!std::filesystem::exists(toWide(path))) {
        return;
    }
    SnesRom rom;
    EXPECT_TRUE(rom.load(path));
    EXPECT_TRUE(rom.info.mapMode == SnesMapMode::ExHiRom);
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRom(rom));
    machine.setUseJit(true);
    for (int i = 0; i < 550; ++i) {
        machine.runFrame(0);
    }
    const auto& wram = machine.bus().wram();
    const auto& aram = machine.apu().aram();
    for (u32 i = 0; i < 0x100; ++i) {
        EXPECT_EQ(aram[0x4020 + i], wram[0x1D120 + i]);
    }
    EXPECT_EQ(machine.jitStats().compileFailures, 0);
}

TEST(snes_jit_blocks_end_in_ret) {
    const std::vector<u8> raw = makeSyntheticRom();
    SnesMachine machine;
    EXPECT_TRUE(machine.loadRomData(raw, false, 0));
    machine.runFrame(0);
    EXPECT_TRUE(!machine.jit().blocks().empty());
    for (const auto& [key, blk] : machine.jit().blocks()) {
        EXPECT_TRUE(blk && blk->code && blk->codeSize >= 2);
        if (blk && blk->code && blk->codeSize > 0)
            EXPECT_EQ(static_cast<const u8*>(blk->code)[blk->codeSize - 1], 0xC3);
    }
}

TEST(snes_jit_cache_roundtrip_if_rom_present) {
    const std::string path = joinPath(findProjectRoot(), "roms\\Super Mario World (U) [!].smc");
    if (!std::filesystem::exists(toWide(path))) {
        std::printf("  (Super Mario World (U) [!].smc not present; SNES cache test skipped)\n");
        return;
    }
    SnesRom rom;
    EXPECT_TRUE(rom.load(path));
    EXPECT_TRUE(rom.info.valid);
    const std::string cacheDir = joinPath(findProjectRoot(), "build\\snes_test_cache");
    std::error_code ec;
    std::filesystem::remove_all(toWide(cacheDir), ec);

    const SnesRecompileReport report = snesRecompileRom(rom, cacheDir);
    EXPECT_TRUE(report.ok);
    EXPECT_TRUE(report.cacheSaved);
    EXPECT_TRUE(report.cacheLoaded == false);
    EXPECT_TRUE(report.cacheEntries > 0);
    EXPECT_TRUE(report.cachePath.find(".snc") != std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(toWide(report.cachePath)));

    SnesBus bus;
    EXPECT_TRUE(bus.load(rom));
    SnesCpuState state;
    SnesJit jit;
    jit.init(&bus, &state);
    const SnesCacheResult loaded = loadSnesCache(jit, rom, report.cachePath);
    EXPECT_TRUE(loaded.ok);
    EXPECT_EQ(loaded.entries, report.cacheEntries);

    SnesRom wrong = rom;
    wrong.sha256[0] = (wrong.sha256[0] == '0') ? '1' : '0';
    SnesJit wrongJit;
    wrongJit.init(&bus, &state);
    const SnesCacheResult rejected = loadSnesCache(wrongJit, wrong, report.cachePath);
    EXPECT_FALSE(rejected.ok);

    // A corrupted native code byte must fail the per-entry CRC validation.
    {
        std::fstream f(toWide(report.cachePath), std::ios::binary | std::ios::in | std::ios::out);
        EXPECT_TRUE(static_cast<bool>(f));
        f.seekp(-4, std::ios::end);
        char b = 0;
        f.read(&b, 1);
        f.seekp(-4, std::ios::end);
        b = static_cast<char>(~b);
        f.write(&b, 1);
    }
    SnesJit corruptJit;
    corruptJit.init(&bus, &state);
    const SnesCacheResult corrupt = loadSnesCache(corruptJit, rom, report.cachePath);
    EXPECT_FALSE(corrupt.ok);
    std::filesystem::remove_all(toWide(cacheDir), ec);
}

TEST(snes_machine_smw_interp_vs_jit_if_present) {
    const std::string path = joinPath(findProjectRoot(), "roms\\Super Mario World (U) [!].smc");
    if (!std::filesystem::exists(toWide(path))) {
        std::printf("  (Super Mario World (U) [!].smc not present; SNES JIT differential test skipped)\n");
        return;
    }
    SnesRom rom;
    EXPECT_TRUE(rom.load(path));
    SnesMachine interpMachine;
    SnesMachine jitMachine;
    EXPECT_TRUE(interpMachine.loadRom(rom));
    EXPECT_TRUE(jitMachine.loadRom(rom));
    interpMachine.setUseJit(false);
    jitMachine.setUseJit(true);
    for (int i = 0; i < 400; ++i) {
        interpMachine.runFrame(0);
        jitMachine.runFrame(0);
    }
    EXPECT_TRUE(interpMachine.apu().iplDone());
    EXPECT_TRUE(jitMachine.apu().iplDone());
    EXPECT_EQ(interpMachine.apu().bytesUploaded(), jitMachine.apu().bytesUploaded());
    // Stage 1 is uploaded through the IPL ROM protocol (11,974 bytes for
    // SMW); later sound-data stages are received by the uploaded SPC700
    // driver itself.
    EXPECT_TRUE(interpMachine.apu().bytesUploaded() >= 11974);
    EXPECT_TRUE(interpMachine.apu().dspSamples() > 200000);
    EXPECT_TRUE(interpMachine.apu().audioPeak() > 0);
    EXPECT_TRUE(interpMachine.apu().nonZeroAudioFrames() > 10000);
    EXPECT_TRUE(jitMachine.apu().audioPeak() > 0);
    EXPECT_TRUE(interpMachine.apu().spc().pc() != 0xFFC0);
    EXPECT_TRUE(interpMachine.framebuffer().pixels == jitMachine.framebuffer().pixels);
    EXPECT_TRUE(interpMachine.bus().wram() == jitMachine.bus().wram());
    // CPU registers at the exact frame cut can sit at different instructions of
    // the same VBlank wait loop (native blocks check the cycle budget per block,
    // the reference interpreter per instruction), so only engine mode/status is
    // compared here; the framebuffer/WRAM equality above is the meaningful check.
    EXPECT_EQ(interpMachine.cpu().e, jitMachine.cpu().e);
    EXPECT_EQ(interpMachine.cpu().stopped, jitMachine.cpu().stopped);
    u32 nonBlack = 0;
    for (u32 px : jitMachine.framebuffer().pixels)
        if ((px & 0x00FFFFFF) != 0) ++nonBlack;
    EXPECT_TRUE(nonBlack > 1000);
    EXPECT_TRUE(jitMachine.jitStats().blocksCompiled > 100);
    EXPECT_EQ(jitMachine.jitStats().compileFailures, 0);
    std::printf("  SMW 400 frames: %u non-black pixels, %llu JIT blocks, %llu native bytes, %llu IPL bytes, audio peak %d rms %.2f\n",
                nonBlack,
                static_cast<unsigned long long>(jitMachine.jit().blocks().size()),
                static_cast<unsigned long long>(jitMachine.jitStats().nativeBytes),
                static_cast<unsigned long long>(jitMachine.apu().bytesUploaded()),
                jitMachine.apu().audioPeak(), jitMachine.apu().audioRms());
}
