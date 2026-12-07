#pragma once
#include "common/rom.h"
#include "hardware/memory/bus.h"
#include "recompiler/m68k/state.h"
#include "recompiler/ir/ir_builder.h"
#include "recompiler/ir/ir_interp.h"
#include "recompiler/ir/optimizer.h"
#include <cstring>
#include <vector>

namespace testutil {

inline void setCode(md::Rom& rom, md::u32 addr, std::initializer_list<md::u8> bytes) {
    md::u32 i = 0;
    for (md::u8 b : bytes) rom.data[addr + i++] = b;
}

struct Env {
    md::Rom rom;
    md::Bus bus;
    md::M68KState state{};

    explicit Env(md::u32 size = 0x2000, md::u32 stack = 0xFFFF00) {
        rom.data.assign(size, 0);
        rom.header.valid = true;
        rom.header.pal = false;
        rom.sha256 = std::string(64, '0');
        bus.init(&rom);
        state.bus = &bus;
        state.a[7] = stack;
        state.pc = 0x200;
        state.sr = 0x2700;
        state.flagZ = 1;
    }

    md::ir::Block build(md::u32 start = 0x200) {
        auto b = md::ir::buildBlock(rom.data.data(), rom.data.size(), start);
        if (!b.ok) throw std::runtime_error("buildBlock failed: " + b.error);
        md::ir::optimize(b.block);
        return std::move(b.block);
    }
};

inline md::u16 read16(const md::Rom& rom, md::u32 a) { return md::readBE16(rom.data.data() + a); }
inline md::u32 read32(const md::Rom& rom, md::u32 a) { return md::readBE32(rom.data.data() + a); }

inline void runProgram(Env& env, int maxBlocks = 4096) {
    for (int i = 0; i < maxBlocks; ++i) {
        if (env.state.stopped) return;
        auto b = md::ir::buildBlock(env.rom.data.data(), env.rom.data.size(), env.state.pc);
        if (!b.ok) return;
        md::ir::optimize(b.block);
        bool endsInReturn = !b.block.code.empty() && b.block.code.back().op == md::ir::Op::Rts;
        md::ir::executeBlock(env.state, b.block);
        if (endsInReturn) return;
    }
}

} // namespace testutil
