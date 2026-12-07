#include "test_framework.h"
#include "test_util.h"
#include "recompiler/ir/optimizer.h"

using namespace md;

TEST(ir_builder_and_optimizer) {
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x70, 0x05,       // MOVEQ #5,D0
        0x56, 0x80,       // ADDQ.L #3,D0
        0x4E, 0x75
    });
    auto b = ir::buildBlock(env.rom.data.data(), env.rom.data.size(), 0x200);
    EXPECT_TRUE(b.ok);
    EXPECT_EQ(b.block.code.size(), 3u);
    auto stats = ir::optimize(b.block);
    std::string dump = ir::dump(b.block);
    EXPECT_TRUE(dump.find("mov") != std::string::npos);
    EXPECT_TRUE(stats.constantsFolded > 0 || stats.flagsRemoved > 0 || stats.movesFolded > 0);
}

TEST(ir_flag_suppression_is_exact) {
    testutil::Env env;
    testutil::setCode(env.rom, 0x200, {
        0x70, 0x01,       // MOVEQ #1,D0 (flags immediately overwritten)
        0x70, 0x02,       // MOVEQ #2,D0
        0x4E, 0x75
    });
    auto b = ir::buildBlock(env.rom.data.data(), env.rom.data.size(), 0x200);
    ir::optimize(b.block);
    ir::executeBlock(env.state, b.block);
    EXPECT_EQ(env.state.d[0], 2u);
    EXPECT_FALSE(env.state.flagZ);
}
