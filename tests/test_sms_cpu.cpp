#include "test_framework.h"
#include "core/mastersystem/cpu/z80.h"
#include <array>
#include <utility>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {

struct TestBus : Z80Bus {
    std::array<u8, 0x10000> mem {};
    u8 ioIn = 0xFF;
    u8 lastOutPortValue = 0;
    u16 lastOutPort = 0;
    std::vector<std::pair<u16, u8>> outLog;

    u8 read(u16 address) override {
        return mem[address];
    }
    void write(u16 address, u8 value) override {
        mem[address] = value;
    }
    u8 in(u16) override {
        return ioIn;
    }
    void out(u16 port, u8 value) override {
        lastOutPort = port;
        lastOutPortValue = value;
        outLog.emplace_back(port, value);
    }
};

} // namespace

TEST(sms_z80_executes_program_and_halts) {
    TestBus bus;
    Z80 cpu;
    cpu.init(&bus);
    cpu.reset();
    // LD A,42h ; LD (2000h),A ; HALT
    const u8 program[] = { 0x3E, 0x42, 0x32, 0x00, 0x20, 0x76 };
    for (size_t i = 0; i < sizeof(program); ++i) {
        bus.mem[i] = program[i];
    }
    cpu.run(64);
    EXPECT_EQ(cpu.a(), 0x42u);
    EXPECT_EQ(bus.mem[0x2000], 0x42u);
    EXPECT_TRUE(cpu.halted());
}

TEST(sms_z80_io_ports_and_interrupt_mode_1) {
    TestBus bus;
    Z80 cpu;
    cpu.init(&bus);
    cpu.reset();
    // LD A,55h ; OUT (7Eh),A ; IN A,(7Fh) ; EI ; NOP
    const u8 program[] = { 0x3E, 0x55, 0xD3, 0x7E, 0xDB, 0x7F, 0xFB, 0x00 };
    for (size_t i = 0; i < sizeof(program); ++i) {
        bus.mem[i] = program[i];
    }
    bus.ioIn = 0xA5;
    cpu.run(64);
    // OUT (n),A puts A on the high address byte; the SMS decodes A7-A0 only.
    EXPECT_EQ(bus.lastOutPort & 0xFF, static_cast<u16>(0x7E));
    EXPECT_EQ(bus.lastOutPortValue, 0x55u);
    EXPECT_EQ(cpu.a(), 0xA5u);

    // Mode 1 interrupt jumps to 38h and pushes the return address.
    bus.mem[0x38] = 0x76; // HALT in the handler
    cpu.requestInterrupt(true);
    cpu.run(32);
    EXPECT_EQ(cpu.pc(), static_cast<u16>(0x39));
}

TEST(sms_z80_adc_sbc_hl_flags) {
    // ADC HL,BC with HL=7FFFh, BC=1, carry clear -> 8000h:
    // S=1, H=1 (carry out of bit 11), P/V=1 (signed overflow), C=0.
    {
        TestBus bus;
        Z80 cpu;
        cpu.init(&bus);
        cpu.reset();
        const u8 program[] = { 0x01, 0x01, 0x00, 0x21, 0xFF, 0x7F, 0xA7, 0xED, 0x4A };
        std::memcpy(bus.mem.data(), program, sizeof(program));
        cpu.run(64);
        EXPECT_EQ(cpu.save().hl, 0x8000u);
        EXPECT_EQ(cpu.save().af & 0xFF, 0x94u); // S + H + P/V
    }
    // SBC HL,BC with HL=8000h, BC=1, carry clear -> 7FFFh:
    // H=1 (borrow from bit 12), P/V=1 (signed overflow), N=1, C=0.
    {
        TestBus bus;
        Z80 cpu;
        cpu.init(&bus);
        cpu.reset();
        const u8 program[] = { 0x01, 0x01, 0x00, 0x21, 0x00, 0x80, 0xA7, 0xED, 0x42 };
        std::memcpy(bus.mem.data(), program, sizeof(program));
        cpu.run(64);
        EXPECT_EQ(cpu.save().hl, 0x7FFFu);
        // H + P/V + N plus the undocumented X/Y bits from result byte 7Fh.
        EXPECT_EQ(cpu.save().af & 0xFF, 0x16u | 0x28u);
    }
}

TEST(sms_z80_inc_dec_8bit_sets_overflow) {
    TestBus bus;
    Z80 cpu;
    cpu.init(&bus);
    cpu.reset();
    // LD A,7Fh ; INC A ; DEC A ; HALT
    const u8 program[] = { 0x3E, 0x7F, 0x3C, 0x3D, 0x76 };
    std::memcpy(bus.mem.data(), program, sizeof(program));
    cpu.stepOne(); // LD A,7Fh
    cpu.stepOne(); // INC A -> 80h
    EXPECT_EQ(cpu.a(), 0x80u);
    EXPECT_EQ(cpu.f() & 0x04, 0x04u); // P/V
    EXPECT_EQ(cpu.f() & 0x02, 0x00u); // N clear for INC
    cpu.stepOne(); // DEC A -> 7Fh
    EXPECT_EQ(cpu.a(), 0x7Fu);
    EXPECT_EQ(cpu.f() & 0x04, 0x04u); // P/V
    EXPECT_EQ(cpu.f() & 0x02, 0x02u); // N set for DEC
}

TEST(sms_z80_daa_ccf_scf_flags) {
    TestBus bus;
    Z80 cpu;
    cpu.init(&bus);
    cpu.reset();
    // LD A,9Ah ; DAA ; SCF ; CCF
    const u8 program[] = { 0x3E, 0x9A, 0x27, 0x37, 0x3F };
    std::memcpy(bus.mem.data(), program, sizeof(program));
    cpu.stepOne();
    cpu.stepOne(); // DAA -> 00h, carry, zero, H (bit 4 of 9Ah^00h)
    EXPECT_EQ(cpu.a(), 0x00u);
    EXPECT_EQ(cpu.f() & 0x51, 0x51u); // Z + H + C
    cpu.stepOne(); // SCF
    EXPECT_EQ(cpu.f() & 0x01, 0x01u);
    cpu.stepOne(); // CCF: carry clear, H = old carry
    EXPECT_EQ(cpu.f() & 0x01, 0x00u);
    EXPECT_EQ(cpu.f() & 0x10, 0x10u);
}

TEST(sms_z80_block_io_transfers_all_bytes_to_port) {
    TestBus bus;
    Z80 cpu;
    cpu.init(&bus);
    cpu.reset();
    // LD HL,1000h ; LD BC,04BEh ; OTIR
    const u8 program[] = { 0x21, 0x00, 0x10, 0x01, 0xBE, 0x04, 0xED, 0xB3 };
    std::memcpy(bus.mem.data(), program, sizeof(program));
    for (u32 i = 0; i < 4; ++i) {
        bus.mem[0x1000 + i] = static_cast<u8>(0xA0 + i);
    }
    cpu.run(128);
    EXPECT_EQ(bus.outLog.size(), static_cast<size_t>(4));
    for (u32 i = 0; i < 4; ++i) {
        EXPECT_EQ(bus.outLog[i].first & 0xFF, 0xBEu);
        EXPECT_EQ(bus.outLog[i].second, static_cast<u32>(0xA0 + i));
    }
    const Z80::Regs regs = cpu.save();
    EXPECT_EQ(regs.bc >> 8, 0u); // B counted down to zero
    EXPECT_EQ(regs.bc & 0xFF, 0xBEu); // C stays the port low byte
    EXPECT_EQ(regs.hl, 0x1004u);
}

TEST(sms_z80_interrupt_is_gated_by_iff1) {
    TestBus bus;
    Z80 cpu;
    cpu.init(&bus);
    cpu.reset();
    // DI ; NOP loop
    bus.mem[0] = 0xF3;
    bus.mem[1] = 0x00;
    bus.mem[2] = 0x18;
    bus.mem[3] = 0xFE;
    cpu.requestInterrupt(true);
    cpu.run(32);
    EXPECT_TRUE(cpu.pc() != 0x38 && cpu.pc() < 0x10);
}
