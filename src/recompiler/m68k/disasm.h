#pragma once
#include "common/types.h"
#include <string>

namespace md::m68k {
std::string disassemble(const u8* rom, size_t size, u32 addr, u8* lengthOut = nullptr,
                        u32 memBase = 0);
} // namespace md::m68k
