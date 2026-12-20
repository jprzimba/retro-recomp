#pragma once
#include "core/megadrive/rom.h"
#include "core/megadrive/hardware/memory/bus.h"
#include "core/megadrive/recompiler/m68k/state.h"
#include "core/megadrive/recompiler/ir/ir_builder.h"
#include "core/megadrive/recompiler/ir/ir_interp.h"
#include "core/megadrive/recompiler/ir/optimizer.h"
#include <cstring>
#include <vector>

namespace testutil {

inline void setCode(RetroRecomp::Rom& rom, RetroRecomp::u32 addr, std::initializer_list<RetroRecomp::u8> bytes) {
    RetroRecomp::u32 i = 0;
    for (RetroRecomp::u8 b : bytes) rom.data[addr + i++] = b;
}

struct Env {
    RetroRecomp::Rom rom;
    RetroRecomp::Bus bus;
    RetroRecomp::M68KState state{};

    explicit Env(RetroRecomp::u32 size = 0x2000, RetroRecomp::u32 stack = 0xFFFF00) {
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

    RetroRecomp::ir::Block build(RetroRecomp::u32 start = 0x200) {
        auto b = RetroRecomp::ir::buildBlock(rom.data.data(), rom.data.size(), start);
        if (!b.ok) throw std::runtime_error("buildBlock failed: " + b.error);
        RetroRecomp::ir::optimize(b.block);
        return std::move(b.block);
    }
};

inline RetroRecomp::u16 read16(const RetroRecomp::Rom& rom, RetroRecomp::u32 a) { return RetroRecomp::readBE16(rom.data.data() + a); }
inline RetroRecomp::u32 read32(const RetroRecomp::Rom& rom, RetroRecomp::u32 a) { return RetroRecomp::readBE32(rom.data.data() + a); }

inline void runProgram(Env& env, int maxBlocks = 4096) {
    for (int i = 0; i < maxBlocks; ++i) {
        if (env.state.stopped) return;
        auto b = RetroRecomp::ir::buildBlock(env.rom.data.data(), env.rom.data.size(), env.state.pc);
        if (!b.ok) return;
        RetroRecomp::ir::optimize(b.block);
        bool endsInReturn = !b.block.code.empty() && b.block.code.back().op == RetroRecomp::ir::Op::Rts;
        RetroRecomp::ir::executeBlock(env.state, b.block);
        if (endsInReturn) return;
    }
}

} // namespace testutil
