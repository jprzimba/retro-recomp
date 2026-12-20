#include "test_framework.h"
#include "test_util.h"
#include "core/megadrive/recompiler/jit.h"
#include "core/megadrive/recompiler/cache.h"
#include "common/paths.h"
#include <filesystem>
#include <fstream>

using namespace RetroRecomp;

TEST(cache_save_load_and_corruption) {
    Rom rom;
    rom.data.assign(0x2000, 0);
    rom.header.valid = true;
    rom.sha256 = std::string(64, 'a');
    Bus bus;
    bus.init(&rom);
    M68KState state{};
    state.bus = &bus;
    state.pc = 0x200;
    state.a[7] = 0xFFFF00;
    testutil::setCode(rom, 0x200, {0x4E, 0x71, 0x4E, 0x75});
    Jit jit;
    jit.init(&rom, &state);
    EXPECT_TRUE(jit.compile(0x200) != nullptr);
    EXPECT_EQ(jit.blocks().size(), 1u);

    std::string dir = joinPath(findProjectRoot(), "build");
    ensureDirectory(dir);
    std::string path = joinPath(dir, "test_cache.mdc");
    std::string err;
    EXPECT_TRUE(saveNativeCache(jit, rom, path, err));
    EXPECT_TRUE(err.empty());

    Jit loaded;
    M68KState state2{};
    state2.bus = &bus;
    loaded.init(&rom, &state2);
    auto res = loadNativeCache(loaded, rom, path);
    EXPECT_TRUE(res.ok);
    EXPECT_EQ(res.entries, 1u);
    EXPECT_EQ(loaded.blocks().size(), 1u);

    // Corrupt one byte and ensure the cache is rejected.
    {
        std::fstream f(toWide(path), std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(-1, std::ios::end);
        char c = 0x00;
        f.write(&c, 1);
    }
    Jit corrupt;
    M68KState state3{};
    state3.bus = &bus;
    corrupt.init(&rom, &state3);
    auto bad = loadNativeCache(corrupt, rom, path);
    EXPECT_FALSE(bad.ok);
    std::filesystem::remove(path);
}
