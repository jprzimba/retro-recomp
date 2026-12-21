#include "test_framework.h"
#include "common/paths.h"
#include "core/psx/cpu/cpu.h"
#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/bios.h"
#include "core/psx/hardware/bus.h"
#include "core/psx/hardware/dma.h"
#include "core/psx/hardware/expansion.h"
#include "core/psx/hardware/gpu/gpu.h"
#include "core/psx/hardware/mdec.h"
#include "core/psx/hardware/io/cdrom_drive.h"
#include "core/psx/hardware/io/joypad.h"
#include "core/psx/hardware/io/timers.h"
#include "core/psx/hardware/ram.h"
#include "core/psx/hardware/spu/spu.h"
#include "core/psx/recompiler/jit.h"
#include "core/psx/settings.h"
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {

struct CpuFixture {
    bios::Bios bios;
    memory::Expansion expansion;
    cpu::Interrupts interrupts;
    memory::Scratchpad scratchpad;
    memory::Ram ram;
    gpu::Gpu gpu;
    mdec::Mdec mdec;
    spu::Spu spu;
    io::Joypad joypad;
    io::CdromDrive cdrom;
    io::Timers timers;
    memory::Dma dma;
    bus::Bus bus;
    Settings settings;
    cpu::Cpu cpu;

    CpuFixture() :
        expansion(""),
        ram(""),
        dma(ram, gpu, interrupts, cdrom, spu, mdec),
        bus(bios, expansion, interrupts, scratchpad, ram, dma, gpu, spu, joypad, cdrom, timers, mdec),
        cpu(bus, settings) {
        interrupts.init(&cpu);
        joypad.init(&interrupts);
        timers.init(&interrupts);
        cdrom.init(&interrupts);
    }

    void writeCode(u32 vaddr, const std::vector<u32> &words) {
        for (size_t i = 0; i < words.size(); ++i) {
            ram.write<u32>((vaddr & 0x1FFFFF) + static_cast<u32>(i * 4), words[i]);
        }
        cpu.reset(vaddr);
    }
};

std::vector<u32> makeProgram() {
    return {
        0x3C081234, // lui   $t0, 0x1234
        0x35085678, // ori   $t0, $t0, 0x5678
        0x24090020, // addiu $t1, $zero, 0x20  (loop counter 32)
        0x2529FFFF, // addiu $t1, $t1, -1      <- loop
        0x1520FFFE, // bne   $t1, $zero, loop
        0x254A0003, // addiu $t2, $t2, 3       (delay slot)
        0xAC0A0100, // sw    $t2, 0x100($zero)
        0x8C0B0100, // lw    $t3, 0x100($zero)
        0x240C0005, // addiu $t4, $zero, 5     (load delay: old $t3 = 0)
        0x016C6821, // addu  $t5, $t3, $t4
        0x01AC0018, // mult  $t5, $t4
        0x00007012, // mflo  $t6
        0x010C001A, // div   $t0, $t4
        0x00007812, // mflo  $t7
        0xAC0F0104, // sw    $t7, 0x104($zero)
        0x340A1234, // ori   $t2, $zero, 0x1234
        0x00000000, // nop
    };
}

bool sameState(const CpuFixture &a, const CpuFixture &b) {
    if (a.cpu.pc() != b.cpu.pc() || a.cpu.hi() != b.cpu.hi() || a.cpu.lo() != b.cpu.lo()) {
        return false;
    }
    for (u32 i = 0; i < 32; ++i) {
        if (a.cpu.registerValue(i) != b.cpu.registerValue(i)) {
            return false;
        }
    }
    return a.ram.data() == b.ram.data();
}

} // namespace

TEST(psx_jit_matches_interpreter_on_alu_branches_and_memory) {
    const auto program = makeProgram();
    CpuFixture interpFixture;
    CpuFixture jitFixture;
    interpFixture.writeCode(0x80000000, program);
    jitFixture.writeCode(0x80000000, program);

    PsxJit jit;
    jit.init(&jitFixture.cpu);
    constexpr u32 kInstructions = 500;
    for (u32 i = 0; i < kInstructions; ++i) {
        interpFixture.cpu.executeJitInstruction(interpFixture.cpu.pc(), interpFixture.cpu.bus().read32(interpFixture.cpu.pc()));
    }
    jit.run(kInstructions);
    EXPECT_TRUE(sameState(interpFixture, jitFixture));
    EXPECT_EQ(interpFixture.cpu.registerValue(9), 0);
    EXPECT_EQ(interpFixture.cpu.registerValue(10), 0x1234);
    EXPECT_EQ(interpFixture.cpu.registerValue(11), 96);
    EXPECT_EQ(interpFixture.cpu.registerValue(12), 5);
    EXPECT_EQ(interpFixture.cpu.registerValue(13), 101);
    EXPECT_EQ(interpFixture.cpu.registerValue(14), 505);
    EXPECT_EQ(interpFixture.cpu.registerValue(15), 0x12345678 / 5);
    EXPECT_EQ(jitFixture.cpu.lo(), 0x12345678 / 5);
    EXPECT_EQ(jitFixture.cpu.hi(), 0x12345678 % 5);
    EXPECT_TRUE(jit.stats().blocksCompiled > 0);
    EXPECT_TRUE(jit.stats().nativeBytes > 0);
    EXPECT_EQ(jit.stats().compileFailures, 0);
    for (const auto &[pc, blk] : jit.blocks()) {
        EXPECT_TRUE(blk && blk->code && blk->codeSize >= 2);
        if (blk && blk->code && blk->codeSize > 0) {
            EXPECT_EQ(static_cast<const u8 *>(blk->code)[blk->codeSize - 1], 0xC3);
        }
    }
}

TEST(psx_jit_recompiles_self_modified_ram_block) {
    CpuFixture interpFixture;
    CpuFixture jitFixture;
    std::vector<u32> program = {
        0x24080001, // addiu $t0, $zero, 1
        0x24090002, // addiu $t1, $zero, 2
        0x00000000, // nop
        0x00000000, // nop
    };
    interpFixture.writeCode(0x80000000, program);
    jitFixture.writeCode(0x80000000, program);
    PsxJit jit;
    jit.init(&jitFixture.cpu);
    jit.run(2);
    for (u32 i = 0; i < 2; ++i) {
        interpFixture.cpu.executeJitInstruction(interpFixture.cpu.pc(), interpFixture.cpu.bus().read32(interpFixture.cpu.pc()));
    }
    EXPECT_TRUE(sameState(interpFixture, jitFixture));

    // Modify the instruction at the current PC; the JIT must detect stale
    // source words and recompile instead of executing cached native bytes.
    const u32 pc = jitFixture.cpu.pc();
    const u32 newInsn = 0x240A0007; // addiu $t2, $zero, 7
    jitFixture.ram.write<u32>(pc & 0x1FFFFF, newInsn);
    interpFixture.ram.write<u32>(pc & 0x1FFFFF, newInsn);
    jit.run(1);
    interpFixture.cpu.executeJitInstruction(pc, newInsn);
    EXPECT_TRUE(sameState(interpFixture, jitFixture));
    EXPECT_EQ(jitFixture.cpu.registerValue(10), 7);
}

TEST(psx_jit_cache_roundtrip) {
    const auto program = makeProgram();
    CpuFixture fixture;
    fixture.writeCode(0x80000000, program);
    PsxJit jit;
    jit.init(&fixture.cpu);
    jit.run(200);
    EXPECT_TRUE(jit.stats().blocksCompiled > 0);
    EXPECT_EQ(jit.stats().compileFailures, 0);

    PsxDisc fakeDisc;
    fakeDisc.sha256 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    fakeDisc.info.fileSize = 1234567;
    const std::string path = joinPath(std::filesystem::temp_directory_path().string(), "retrorecomp_psx_jit_test.psxc");
    std::string error;
    EXPECT_TRUE(savePsxCache(jit, fakeDisc, path, error));

    CpuFixture fixture2;
    fixture2.writeCode(0x80000000, program);
    PsxJit jit2;
    jit2.init(&fixture2.cpu);
    const PsxCacheResult result = loadPsxCache(jit2, fakeDisc, path);
    EXPECT_TRUE(result.ok);
    EXPECT_TRUE(result.entries > 0);
    EXPECT_EQ(jit2.stats().cacheBlocksLoaded, result.entries);
    // Loaded code executes the same program correctly and matches interpreter.
    jit2.run(200);
    CpuFixture interpFixture;
    interpFixture.writeCode(0x80000000, program);
    for (u32 i = 0; i < 200; ++i) {
        interpFixture.cpu.executeJitInstruction(interpFixture.cpu.pc(), interpFixture.cpu.bus().read32(interpFixture.cpu.pc()));
    }
    EXPECT_TRUE(sameState(interpFixture, fixture2));
    std::error_code ec;
    std::filesystem::remove(path, ec);
}
