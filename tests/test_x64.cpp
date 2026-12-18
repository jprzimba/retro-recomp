#include "test_framework.h"
#include "megadrive/recompiler/x64/emitter.h"

using namespace RetroRecomp;

TEST(emitter_basic_encodings) {
    x64::Emitter e;
    e.movRegImm32(x64::RAX, 0x12345678);
    const u8 expected[] = {0xB8, 0x78, 0x56, 0x34, 0x12};
    EXPECT_EQ(e.code.size(), sizeof(expected));
    for (size_t i = 0; i < sizeof(expected); ++i) EXPECT_EQ(e.code[i], expected[i]);

    x64::Emitter f;
    f.aluRegReg(0, x64::RAX, x64::RBX, x64::D);
    EXPECT_EQ(f.code.size(), 2u);
    EXPECT_EQ(f.code[0], 0x01);
    EXPECT_EQ(f.code[1], 0xD8);

    x64::Emitter g;
    g.movRegMem(x64::RAX, x64::R15, 0x20, x64::D);
    EXPECT_EQ(g.code.size(), 4u);
    EXPECT_EQ(g.code[0], 0x41);
    EXPECT_EQ(g.code[1], 0x8B);
    EXPECT_EQ(g.code[2], 0x47);
    EXPECT_EQ(g.code[3], 0x20);
}

TEST(emitter_labels) {
    x64::Emitter e;
    x64::Emitter::Label l;
    e.jmp(l);
    e.movRegImm32(x64::RAX, 1);
    e.bind(l);
    e.ret();
    EXPECT_EQ(e.code.back(), 0xC3);
    EXPECT_EQ(e.code.size(), 11u);
}
