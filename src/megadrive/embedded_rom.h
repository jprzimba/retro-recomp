#pragma once
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp {

// The release game executable carries the user's ROM after the PE image:
//   [ROM bytes][u64 size][64-byte SHA-256 hex][8-byte MDROM1 magic]
// The Windows loader ignores the trailer. This lets the generated game run
// without the external ROM file. The ROM is never written to source control.
constexpr u32 kEmbeddedRomLimit = 32 * 1024 * 1024;

struct EmbeddedRom {
    bool present = false;
    std::vector<u8> data;
    std::string sha256;
};

bool appendEmbeddedRom(const std::string& sourceExe, const std::string& destination,
                       const std::vector<u8>& romData, const std::string& sha256,
                       std::string& error);

EmbeddedRom readEmbeddedRom(const std::string& exePath);

// Reads only the trailer header; useful for launcher validation without
// allocating the full ROM image.
std::string readEmbeddedRomHash(const std::string& exePath);

} // namespace RetroRecomp
