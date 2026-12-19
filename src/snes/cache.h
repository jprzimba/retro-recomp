#pragma once
// SNES native-code cache identity. The Mega Drive cache keys entries by ROM
// SHA-256 alone; a future platform's entries must additionally carry the
// platform, guest CPU state layout and host backend so they can never be
// served to another pipeline (AGENTS.md §5, §6). SNES cache files use the
// `.snc` extension and live in their own directory.
#include "common/types.h"
#include <string>

namespace RetroRecomp::snes {

inline constexpr u32 kSnesCacheVersion = 3;
inline constexpr const char* kSnesCacheDirName = "snes_cache";
inline constexpr const char* kSnesCacheExtension = ".snc";

// guestStateLayout: stable identifier of the 65C816 architectural state
// layout, e.g. "cpu65c816-v1". hostBackend: e.g. "x64".
// Result: snes-<guestStateLayout>-<hostBackend>-v<version>-<rom sha256>.
std::string snesCacheKey(const std::string& romSha256, const char* guestStateLayout,
                         const char* hostBackend);

} // namespace RetroRecomp::snes
