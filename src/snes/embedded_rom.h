#pragma once
// SNES release executable trailer. Same on-disk layout as the Mega Drive
// trailer (ROM bytes + u64 size + 64-byte SHA-256 hex + 8-byte magic), but
// with its own magic so a Mega Drive release can never be mistaken for a SNES
// one (and vice versa). The Windows loader ignores the trailer.
#include "common/types.h"
#include <string>
#include <vector>

namespace RetroRecomp::snes {
constexpr u32 kSnesEmbeddedRomLimit = 32 * 1024 * 1024;

struct SnesEmbeddedRom {
    bool present = false;
    std::vector<u8> data;
    std::string sha256;
};

// Appends `romData` and the SNES trailer to a copy of `sourceExe`.
bool appendEmbeddedSnesRom(const std::string& sourceExe, const std::string& destination,
                           const std::vector<u8>& romData, const std::string& sha256,
                           std::string& error);

// Reads the embedded SNES ROM (or reports that the file carries no SNES
// trailer; a Mega Drive trailer with MDROM1 will read as absent here).
SnesEmbeddedRom readEmbeddedSnesRom(const std::string& exePath);

// Reads only the trailer header; useful for validation without allocating the
// full ROM image.
std::string readEmbeddedSnesRomHash(const std::string& exePath);
} // namespace RetroRecomp::snes
